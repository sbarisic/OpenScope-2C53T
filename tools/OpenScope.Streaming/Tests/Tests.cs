using Xunit;
using static System.Buffers.Binary.BinaryPrimitives;
using System.Text.Json;

namespace OpenScope.Streaming;

public class Tests
{
    static byte[] Frame => Convert.FromHexString(File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "stream.hex")).Trim());

    [Fact]
    public void EverySplitMatchesFirmware()
    {
        byte[] frame = Frame;
        for (int i = 0; i <= frame.Length; i++)
        {
            var parser = new FrameReader();
            int received = 0;
            void Check(byte cmd, byte[] p)
            {
                Assert.Equal(Wire.Data, cmd);
                var b = new Timeline(123).Accept(p);
                Assert.NotNull(b);
                Assert.True(Wire.PatternMatches(b));
                received++;
            }
            parser.Feed(frame.AsSpan(0, i), Check);
            parser.Feed(frame.AsSpan(i), Check);
            Assert.Equal(1, received);
        }
    }

    [Fact]
    public void BadCrcWithValidXorAndOversizeCanResync()
    {
        byte[] bad = Frame;
        bad[44] ^= 1; bad[76] ^= 1;
        var parser = new FrameReader();
        int received = 0;
        parser.Feed([0xaa, 0xa2, 0xff, 0xff, .. bad, .. Frame, .. Frame], (_, _) => received++);
        Assert.Equal(2, received);
        Assert.True(parser.BadFrames >= 2);
    }

    [Fact]
    public void IdsDuplicatesGapsAndLongSessions()
    {
        var t = new Timeline(123);
        byte[] p = Frame[4..^1];
        Assert.Null(new Timeline(42).Accept(p));
        Assert.NotNull(t.Accept(p));
        Assert.Null(t.Accept(p));
        WriteUInt64LittleEndian(p.AsSpan(8), 5512);
        Assert.Equal(5000UL, t.Accept(p)!.Gap);
        WriteUInt64LittleEndian(p.AsSpan(8), 1UL << 34);
        Assert.NotNull(t.Accept(p));
        Assert.Equal((1UL << 34) + 512, t.Next);
    }

    [Fact]
    public void CommandsMatchDevice()
    {
        Assert.Equal(new byte[] { 0xaa, 0x30, 0, 1, 1, 0x30 }, Wire.Request(Wire.Caps, 0));
        Assert.Equal(new byte[] { 0x7b, 0, 0, 0, 3, 1, 1 }, Wire.Request(Wire.Start, 123, 3, 1, 1)[4..^1]);
    }

    [Fact]
    public async Task RawRecordingPreservesGapWithoutInventingSamples()
    {
        string stem = Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString());
        try
        {
            var r = new Recorder(stem, 123, 0, true, 0);
            r.Add(new Block(7, [1, 2], 0, 0));
            r.Add(new Block(5009, [3, 4], 5000, 1));
            await r.Finish("interrupted", 5011);
            Assert.Equal(new byte[] { 1, 2, 3, 4 }, await File.ReadAllBytesAsync(stem + ".u8"));
            var lines = File.ReadAllLines(stem + ".jsonl");
            using var gap = JsonDocument.Parse(lines[2]);
            Assert.Equal(5000, gap.RootElement.GetProperty("count").GetInt32());
            Assert.Contains("interrupted", lines[^1]);
        }
        finally { File.Delete(stem + ".u8"); File.Delete(stem + ".jsonl"); }
    }

    [Fact]
    public async Task RecordingIncludesInitialAndTrailingLoss()
    {
        string stem = Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString());
        try
        {
            var r = new Recorder(stem, 123, 0, true, 0, 1000);
            r.Add(new Block(1512, [1, 2], 512, 1));
            await r.Finish("Saved", 2538);
            var lines = File.ReadAllLines(stem + ".jsonl");
            using var before = JsonDocument.Parse(lines[1]);
            using var after = JsonDocument.Parse(lines[3]);
            Assert.Equal(512, before.RootElement.GetProperty("count").GetInt32());
            Assert.Equal(1024, after.RootElement.GetProperty("count").GetInt32());
            Assert.Equal(2, new FileInfo(stem + ".u8").Length);
        }
        finally { File.Delete(stem + ".u8"); File.Delete(stem + ".jsonl"); }
    }

    static float[] Tone(double hz, double rate)
    {
        var a = new AudioMonitor(rate);
        var output = new float[4800];
        var bytes = Enumerable.Range(0, (int)(rate * 0.16)).Select(i => (byte)(128 + 90 * Math.Sin(2 * Math.PI * hz * i / rate))).ToArray();
        a.Add(new Block(0, bytes, 0, 0));
        a.Read(output, 1);
        Assert.Equal(0, a.Underruns);
        return output;
    }

    [Theory]
    [InlineData(50)]
    [InlineData(25)]
    [InlineData(16)]
    [InlineData(13)]
    [InlineData(12)]
    [InlineData(5)]
    [InlineData(4)]
    [InlineData(3)]
    public void PassbandAndAliasRejection(int divisor)
    {
        double rate = Wire.Clock / (double)divisor;
        var tone = Tone(1000, rate);
        int rises = Enumerable.Range(1, 4799).Count(i => tone[i - 1] < 0 && tone[i] >= 0);
        Assert.InRange(rises, 99, 101);
        Assert.InRange(tone.Max(), 0.65f, 0.8f);
        Assert.True(Tone(40000, rate).Skip(480).Max(Math.Abs) < 0.012);
    }

    [Fact]
    public void ResamplingRemainsContinuousAcrossTheRingBoundary()
    {
        double rate=Wire.Clock / 3.0;
        var a = new AudioMonitor(rate);
        float[] output = new float[480];
        long input = 0;
        for (int step=0; step<60; step++)
        {
            long target = (long)(rate*(0.15+step/100.0));
            byte[] data = new byte[target-input];
            for(int i=0; i<data.Length; i++)
                data[i] = (byte)(128 + 80*Math.Sin((input+i)*(2*Math.PI*1000/rate)));
            a.Add(new Block((ulong)input,data,0,0));
            input = target;
            a.Read(output,1);
            Assert.All(output,x=>Assert.True(float.IsFinite(x)));
            Assert.InRange(output.Max(),0.60f,0.65f);
            for (int i=1;i<output.Length;i++)
                Assert.True(Math.Abs(output[i]-output[i-1])<0.09f);
        }
        Assert.Equal(0,a.Underruns+a.Overruns);
    }

    [Fact]
    public void GapIsSilentAndStarvationRebuffers()
    {
        var a = new AudioMonitor();
        byte[] input = Enumerable.Range(0, 20000).Select(i => (byte)(128 + 70 * Math.Sin(i * 0.03))).ToArray();
        a.Add(new Block(0, input, 0, 0));
        a.Add(new Block(20000, input, 0, 0));
        a.Read(new float[3000], 1);
        a.Add(new Block(45000, input, 5000, 0));
        var samples = new float[11000];
        a.Read(samples, 1);
        Assert.True(samples.Skip(4800).Take(650).All(x => x == 0));
        Assert.Equal(1, a.Underruns);
    }
}
