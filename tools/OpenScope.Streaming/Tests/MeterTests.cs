using static System.Buffers.Binary.BinaryPrimitives;
using Xunit;
namespace OpenScope.Streaming;

public sealed class MeterTests : IDisposable
{
    readonly DirectoryInfo dir = Directory.CreateTempSubdirectory("openscope-");
    string FileName => Path.Combine(dir.FullName, "session.osmeter");
    public void Dispose() => dir.Delete(true);
    sealed class Serial(byte[] reply) : MemoryStream(reply)
    {
        public override void Write(byte[] data, int pos, int count) { Assert.Equal(0xaa, data[pos]); }
    }
    static byte[] Payload()
    {
        byte[] b = new byte[72];
        b[0] = 1; b[2] = 1; b[4] = 42; b[8] = 1; b[16] = 100; b[20] = 37; b[28] = 2; b[29] = 255; b[31] = 1;
        for (int i = 0; i < 2; ++i)
        {
            var v = b.AsSpan(32 + i * 20);
            v[0] = (byte)(37 + i); v[4] = (byte)(90 + i); v[8] = 1;
            WriteInt32LittleEndian(v[12..], -110);
            v[19] = 4;
        }
        return b;
    }
    [Fact]
    public void FramingAndSequence()
    {
        var b = Payload();
        var frame = Wire.Wrap(0x96, b);
        var poll = MeterBatch.Read(new Serial(frame), 0x2c, 42, 37);
        Assert.Equal(39u, poll.Next); Assert.Equal(2, poll.Points.Length);
        Assert.Equal("-0.0110 V", poll.Points[1].Label);
        Assert.Throws<InvalidDataException>(() => MeterBatch.Read(new Serial(frame), 0x2c, 42, 39));
        Assert.Throws<InvalidDataException>(() => MeterBatch.Read(new Serial(frame), 0x2c, 41, 37));
        Assert.Throws<EndOfStreamException>(() => MeterBatch.Read(new Serial(frame[..^1]), 0x2c, 42, 37));
        frame[^1] ^= 1;
        Assert.Throws<InvalidDataException>(() => MeterBatch.Read(new Serial(frame), 0x2c, 42, 37));
        b[52] = 39;
        Assert.Throws<InvalidDataException>(() => MeterBatch.Parse(b));
        b[52] = 38; b[50] = 99;
        Assert.Throws<InvalidDataException>(() => MeterBatch.Parse(b));
        Assert.Throws<NotSupportedException>(() => MeterBatch.Read(new Serial(Wire.Wrap(0x82, [1])), 0x2b, 42));
    }
    [Fact]
    public async Task SegmentsAndReconnect()
    {
        var session = new MeterSession(null!, "ABC");
        var b = MeterBatch.Parse(Payload());
        session.Accept(b with { Points = [] }, 0, true);
        Assert.Throws<InvalidOperationException>(() => session.Select(4, 2));
        session.StartFile(FileName);
        session.Accept(b, 0, false);
        MeterPoint Entry(byte mode, MeterKind k, uint gen, int v = 0, byte unit = 0) =>
            new(0, 0, 0, mode, k, v, unit, 0, 100, 42, gen);
        session.Accept(b with
        {
            Mode = 7,
            Generation = 2,
            Lost = 1,
            Points = [
            Entry(0,MeterKind.Hold,1),b.Points[0],Entry(0,MeterKind.Resume,1),
            Entry(7,MeterKind.Switching,2),Entry(7,MeterKind.Function,2),Entry(7,MeterKind.Contact,2),
            Entry(7,MeterKind.Value,2,2,4),Entry(7,MeterKind.Break,2),Entry(7,MeterKind.Open,2)]
        }, 0, false);
        session.Online = false;
        session.Accept(b with { Mode = 7, Generation = 2, Boot = 43, Points = [] }, 0, true);
        session.Accept(b with { Generation = 3, Points = [Entry(0, MeterKind.Function, 3), Entry(0, MeterKind.Overload, 3)] }, 0, false);
        await session.StopFile();
        var a = new MeterArchive(FileName);
        Assert.True(a.Complete); Assert.Equal("ABC", a.Serial);
        Assert.Equal(new byte[] { 0, 7, 0 }, a.Segments().Select(x => x.Mode));
        var view = a.View(1, 0, 5000);
        Assert.Equal(3, view.Count); Assert.Equal(-.011, view.Avg, 6);
        Assert.Contains(view.Events, x => x.Kind == MeterKind.Hold);
        Assert.Contains(view.Events, x => x.Kind == MeterKind.Overwrite);
        Assert.Equal(1, a.View(2, 0, 5000).Breaks);
        Assert.Contains(a.View(2, 0, 5000).Events, x => x.Kind == MeterKind.Reconnect);
        Assert.Equal(0, a.View(3, 0, 5000).Count);
        a.Export(FileName + ".csv");
        var csv = File.ReadAllLines(FileName + ".csv");
        Assert.Equal(3, csv.Count(s => s.Contains("Value,-0.0110,V")));
        Assert.Contains(csv, s => s.Contains("Overload,,,"));
        Assert.Throws<IOException>(() => a.Export(FileName));
        Assert.Throws<IOException>(() => new MeterStore(FileName, "", DateTimeOffset.UtcNow, 0));
    }
    [Fact]
    public async Task FullDayHistoryWhileWriting()
    {
        var writer = new MeterStore(FileName, "ABC", DateTimeOffset.UtcNow, 0);
        for (int i = 0; i < 518400; i++)
        {
            await writer.ReplayAsync(new(i * 1000L / 6, i, 1, 6, MeterKind.Value, i % 2 == 0 ? 1 : 1200, i % 2 == 0 ? (byte)5 : (byte)4));
            if (i == 400000)
            {
                var open = new MeterArchive(FileName);
                Assert.False(open.Complete);
                Assert.Equal(360, open.View(1, 0, 59999).Count);
            }
        }
        await writer.Finish();
        Assert.Null(writer.Error);
        var a = new MeterArchive(FileName);
        var view = a.View(1, 0, 86400000);
        Assert.Equal(518400, view.Count);
        Assert.Equal(1100, view.Avg, 6); Assert.Equal(1000, view.Min); Assert.Equal(1200, view.Max);
        Assert.InRange(view.Points.Length, 1, 2900);
        Assert.Equal(86399833, a.Segments().Single().End);
    }
    [Fact]
    public async Task PlaybackKeepsGapAndTruncatedPrefix()
    {
        var recorder = new Recorder(FileName, 1, 3, false, 0, 500, 125);
        byte[] tone = Enumerable.Range(0, 25000).Select(i => (byte)(128 + 90 * Math.Sin(i * Math.PI / 125))).ToArray();
        recorder.Add(new(500, tone, 0, 0)); recorder.Add(new(30500, tone, 5000, 0));
        await recorder.Finish("stop", 55500);
        var r = new RecordingReview(FileName + ".u8");
        Assert.True(r.Complete); Assert.Equal(55000, r.Length); Assert.Equal(1, r.Gaps);
        Assert.Equal(125d, r.Zero);
        Assert.Equal(2, r.Window(24995, 5010).Count());
        Assert.Empty(r.Window(25000, 5000));
        var audio = r.Playback(0, default).SelectMany(x => x).ToArray();
        Assert.Equal(10560, audio.Length);
        Assert.All(audio[4800..5760], x => Assert.Equal(0f, x));
        Assert.Contains(audio[..4800], x => x > .1f); Assert.Contains(audio[5760..], x => x > .1f);
        using (var f = File.OpenWrite(FileName + ".u8")) f.SetLength(25005);
        var partial = new RecordingReview(FileName + ".jsonl");
        Assert.False(partial.Complete); Assert.Single(partial.Window(0, 55000));
    }
    [Fact]
    public async Task EventOnlyContinuitySession()
    {
        var w = new MeterStore(FileName, "ABC", DateTimeOffset.UtcNow, 0);
        w.Write(new(100, 1, 1, 7, MeterKind.Contact));
        w.Write(new(115, 2, 1, 7, MeterKind.Break));
        w.Write(new(280, 3, 1, 7, MeterKind.Disconnect));
        await w.Finish();
        var a = new MeterArchive(FileName);
        Assert.Equal(280, Assert.Single(a.Segments()).End);
        Assert.Equal(1, a.View(1, 0, 280).Breaks);
        Assert.True(a.View(1, 150, 210).ClosedAtStart);
        Assert.Null(a.View(1, 281, 300).ClosedAtStart);
    }

    [Fact]
    public void WraparoundAndQueueLoss()
    {
        var b = Payload();
        WriteUInt32LittleEndian(b.AsSpan(20), uint.MaxValue);
        WriteUInt32LittleEndian(b.AsSpan(32), uint.MaxValue);
        WriteUInt32LittleEndian(b.AsSpan(52), 0);
        b[24] = 2;
        var poll = MeterBatch.Read(new Serial(Wire.Wrap(0x96, b)), 0x2c, 42, uint.MaxValue - 2);
        Assert.Equal(1u, poll.Next);
        Assert.Equal(2u, poll.Lost);
        var burst = MeterArchive.Summarize(Enumerable.Range(0, 10000).Select(i =>
            new MeterPoint(i, 0, 1, 7, i % 2 == 0 ? MeterKind.Contact : MeterKind.Break)), 0, 100000000);
        Assert.Equal(5000, burst.Breaks);
        Assert.True(burst.Points.Length < 15);
        Assert.Equal(1000, burst.Events.Length);
    }

    [Fact]
    public async Task InterleavedAndUnknownTimebase()
    {
        var a = new ScopeSnapshot(2, 0, 125000000, 1, false, Enumerable.Repeat((byte)120, 1023).ToArray())
        { Ordered = true, Timebase = 4, HeadSkip = 1, Flags = 2 };
        var right = a with { Channel = 1, Samples = (byte[])a.Samples.Clone() };
        right.Samples[32] = 0;
        var file = FileName + ".scope.jsonl";
        var writer = new SnapshotArchive(file);
        writer.Add(Ch1Lanes.Combine(a, right));
        writer.Add(a with { Rate = 0, Ordered = false });
        writer.Finish("stop"); await writer.Completion;
        var r = new RecordingReview(file);
        var pair = r.Capture(0);
        Assert.Equal(250000000u, pair.Rate);
        Assert.Equal(2046, pair.Samples.Length);
        Assert.True(pair.AtRail);
        Assert.False(SnapshotSpectrum.Supports(r.Capture(1)));
        File.WriteAllText(file, File.ReadAllText(file).Replace("\"headSkip\":1", "\"headSkip\":0"));
        Assert.Throws<InvalidDataException>(() => new RecordingReview(file));
    }

    [Fact]
    public void LegacyHeaderAndLargeLogicalGap()
    {
        long first = 1L << 33;
        string stem = FileName;
        File.WriteAllBytes(stem + ".u8", [1, 2, 3, 4]);
        File.WriteAllLines(stem + ".jsonl", [
            """{"type":"session","format":"unsigned-8","rate":250000,"source":1}""",
            """{"type":"data","first":0,"offset":0,"count":2}""",
            """{"type":"gap","first":2,"count":8589934590}""",
            """{"type":"data","first":8589934592,"offset":2,"count":2}""",
            """{"type":"end","next":8589934594}"""
        ]);
        var r = new RecordingReview(stem + ".jsonl");
        Assert.True(r.Complete); Assert.Equal(first + 2, r.Length);
        Assert.Equal(new byte[] { 3, 4 }, r.Window(first, 2).Single().Samples);
        Assert.True(r.Playback(first - 1000, default).First().Take(190).All(x => x == 0));
    }

    [Fact]
    public async Task IndependentScopeRecords()
    {
        var path = FileName + ".scope.jsonl";
        var writer = new SnapshotArchive(path);
        var frame = new ScopeSnapshot(1, 0, 125000000, 1, false, new byte[1024]) { Ordered = true };
        writer.Add(frame with { Second = frame with { Channel = 1 } });
        writer.Add(frame with { Id = 5 });
        writer.Finish("stop"); await writer.Completion;
        var r = new RecordingReview(path);
        Assert.True(r.Complete); Assert.Equal(2, r.Count);
        Assert.Equal(1, r.Capture(0).Second!.Channel); Assert.Null(r.Capture(1).Second);
        Assert.Equal(5u, r.Capture(1).Id);
        File.AppendAllText(path, "bad");
        Assert.False(new RecordingReview(path).Complete);
    }
}
