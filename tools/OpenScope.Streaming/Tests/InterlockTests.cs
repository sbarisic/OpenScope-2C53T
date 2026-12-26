using static System.Buffers.Binary.BinaryPrimitives;
using Microsoft.Data.Sqlite;
using Xunit;

namespace OpenScope.Streaming;

public sealed class InterlockTests : IDisposable
{
    readonly DirectoryInfo dir = Directory.CreateTempSubdirectory("guard-");
    string PathName => Path.Combine(dir.FullName, "test.osmeter");
    public void Dispose() => dir.Delete(true);
    sealed class Serial(byte[] reply) : MemoryStream(reply)
    {
        public byte[] Request = [];
        public override void Write(byte[] data, int pos, int count) => Request = data[pos..(pos + count)];
    }
    static byte[] Packet()
    {
        byte[] p = new byte[56];
        p[0] = 1; p[1] = 4; p[2] = 1; p[3] = 6;
        p[4] = 14; p[8] = 2; p[12] = 9; p[16] = 17;
        WriteInt32LittleEndian(p.AsSpan(20), -103000);
        p[25] = 1; p[26] = 100; p[27] = 50; p[31] = 1;
        p[32] = 85; p[36] = 90; p[40] = 17; p[44] = 9;
        WriteInt32LittleEndian(p.AsSpan(48), -103000);
        p[52] = 4; p[53] = 1; p[54] = 6;
        return p;
    }
    [Fact]
    public void PolicyIsIndependentOfQualification()
    {
        var p = Packet();
        Assert.True(GuardBatch.Parse(p).Enabled);
        p[0]=2;
        Assert.False(GuardBatch.Parse(p).Enabled);
        p[28]=2;
        Assert.True(GuardBatch.Parse(p) is { Enabled:true, Verified:false });
        p[28]=6;
        Assert.True(GuardBatch.Parse(p).ConfigFault);
        p[28]=4;
        Assert.Throws<InvalidDataException>(()=>GuardBatch.Parse(p));
    }
    [Fact]
    public void CursorLossAndCancel()
    {
        var io = new Serial(Wire.Wrap(0x99, Packet()));
        var g = GuardBatch.Read(io, 12);
        Assert.True(g.Active && g.Remote && !g.Verified);
        Assert.Equal(15u, g.Next);
        Assert.Equal(2u, g.Lost);
        Assert.Equal("-0.103 V DC", g.State.Voltage);
        Assert.Equal(g.State with { Tick = 90 }, Assert.Single(g.Events));
        Assert.Throws<InvalidDataException>(() => GuardBatch.Parse(Packet(), 11));
        io.Position = 0;
        GuardBatch.Read(io, 12, intent: 17);
        Assert.Equal(Wire.Wrap(0x2f, [1, 12, 0, 0, 0, 17, 0, 0, 0]), io.Request);
        io.Position = 0;
        GuardBatch.Read(io, 12, g.State);
        Assert.Equal(Wire.Wrap(0x2f, [1, 12, 0, 0, 0, 17, 0, 0, 0, 9, 0, 0, 0]), io.Request);
        var bad = Wire.Wrap(0x99, Packet()); bad[^1] ^= 1;
        Assert.Throws<InvalidDataException>(() => GuardBatch.Read(new Serial(bad)));
        Assert.Throws<NotSupportedException>(() => GuardBatch.Read(new Serial(Wire.Wrap(0x82, [1]))));
    }
    [Theory]
    [InlineData(0, 3)]
    [InlineData(1, 9)]
    [InlineData(25, 2)]
    [InlineData(26, 0)]
    [InlineData(27, 101)]
    [InlineData(28, 2)]
    [InlineData(52, 9)]
    [InlineData(53, 10)]
    [InlineData(54, 11)]
    [InlineData(55, 2)]
    public void Malformed(int offset, byte value)
    {
        var p = Packet(); p[offset] = value;
        Assert.Throws<InvalidDataException>(() => GuardBatch.Parse(p));
    }
    static MeterBatch Voltage() => new(1, 100, 0, 1, 0, 0, 0, 1, 0, []);
    [Fact]
    public void RefuseLegacyAndBusy()
    {
        var s = new MeterSession(null!, "sample");
        s.Accept(Voltage(), 0, true);
        Assert.Throws<InvalidOperationException>(() => s.Select(6, 1));
        s.Accept(Voltage(), 0, false, GuardBatch.Parse(Packet()));
        Assert.Contains("Blocked", s.Status);
        Assert.Throws<InvalidOperationException>(() => s.Select(2, 1));
        Assert.Throws<InvalidOperationException>(() => s.Select(0, 1));
    }
    [Theory]
    [InlineData(GuardPhase.AC, GuardPhase.DC)]
    [InlineData(GuardPhase.DC, GuardPhase.AC)]
    public void OneGapForBothChecks(GuardPhase first, GuardPhase second)
    {
        var s = new MeterSession(null!, "sample");
        var g = GuardBatch.Parse(Packet()) with { Lost = 0 };
        var b = Voltage();
        s.Accept(b, 0, true, g with { Events = [g.State with { Phase = first }] });
        s.Accept(b with { Points = [new(0, 0, 0, 0, MeterKind.Switching, Tick: 88)] }, 0, false,
            g with { Events = [g.State with { Phase = second, Tick = 90 }] });
        Assert.Equal(1, s.Gaps);
        s.Accept(b, 0, false, g with { Events = [g.State with { Phase = GuardPhase.Idle }] });
        s.Accept(b, 0, false, g);
        Assert.Equal(2, s.Gaps);
    }
    [Fact]
    public async Task StoreGapWithEvidence()
    {
        var s = new MeterSession(null!, "sample");
        var g = GuardBatch.Parse(Packet());
        var b = Voltage();
        s.Accept(b, 0, true, g with { State = g.State with { Phase = GuardPhase.Idle }, Events = [], Lost = 0 });
        s.StartFile(PathName);
        s.Accept(b with { Points = [new(0, 0, 0, 0, MeterKind.Value, 3, Tick: 80, Boot: 1, Generation: 1)] }, 0, false, g);
        await s.StopFile();
        var a = new MeterArchive(PathName);
        Assert.Single(a.Segments());
        var v = a.View(1, 0, 5000);
        Assert.Equal(1, v.Count);
        Assert.Equal(3d, v.Avg);
        Assert.Equal(0, v.Breaks);
        var p = Assert.Single(v.Events, e => e.Kind == MeterKind.Interlock);
        Assert.True(p.Gap);
        Assert.Equal(g.Events[0], p.Guard);
        Assert.Contains(v.Events, e => e.Kind == MeterKind.Overwrite);
        a.Export(PathName + ".csv");
        Assert.Contains("17,9,Blocked,Voltage,Resistance,DC,-103000", File.ReadAllText(PathName + ".csv"));
    }
    [Fact]
    public async Task OlderRecording()
    {
        var w = new MeterStore(PathName, "sample", DateTimeOffset.UtcNow, 0);
        w.Write(new(10, 1, 1, 0, MeterKind.Value, 2));
        await w.Finish();
        using (var db = new SqliteConnection($"Data Source={PathName};Pooling=false"))
        {
            db.Open();
            using var cmd = db.CreateCommand();
            cmd.CommandText = "DROP TABLE guard_event; PRAGMA user_version=1";
            cmd.ExecuteNonQuery();
        }
        var a = new MeterArchive(PathName);
        Assert.Equal(2d, a.View(1, 0, 500).Avg);
        a.Export(PathName + ".csv");
        Assert.Contains("Value,2,V", File.ReadAllText(PathName + ".csv"));
    }
}
