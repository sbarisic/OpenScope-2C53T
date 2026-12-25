using Xunit;
using static System.Buffers.Binary.BinaryPrimitives;

namespace OpenScope.Streaming;

// Loop the real host state machine through a deterministic device. No COM
// ports, Windows audio endpoints or physical buttons are involved.
public sealed class SessionTests
{
    sealed class FakeScope : IMonitor
    {
        public int Opens, Starts, GroupProbes;
        public bool GroupSupport, LegacyGroups;
        public byte StartError;
        public volatile ushort ZeroQ8;
        public volatile byte NativeDivisor, ImageMode = 1;
        public volatile bool PullCable, PressOk, WrongDevice;
        public int SettleMs => 0;
        public Stream Open()
        {
            if (WrongDevice) throw new IOException("Wrong device");
            Opens++;
            return new Endpoint(this);
        }
        public IDisposable Listen(AudioMonitor monitor, Func<float> volume, Action<string> failed)
            => throw new IOException("No speaker");

        sealed class Endpoint(FakeScope owner) : MemoryStream
        {
            readonly Queue<byte[]> frames = new();
            readonly byte[] state = new byte[owner.NativeDivisor == 0 ? 44 : 50];
            ulong first;
            public override void Write(byte[] data, int offset, int count)
            {
                if (data[1] == Wire.Caps)
                {
                    if (state.Length == 50)
                    {
                        byte d = owner.NativeDivisor;
                        byte[] caps = [2,owner.ImageMode,1,3,0,0,0,0,0,2,255,3,1,2,50,d,d,0,0,0];
                        if (owner.GroupSupport && count==7 && data[5] is 3 or 4 or 5 or 6 or 7)
                        {
                            owner.GroupProbes++;
                            if (data[5]>=5 && owner.LegacyGroups)
                            {
                                frames.Enqueue(Wire.Wrap(0x82,[13]));
                                return;
                            }
                            Array.Resize(ref caps,68);
                            caps[12]=255;
                            caps[13]=49;
                            for (int i=0;i<49;i++) caps[14+i]=(byte)(50-i);
                            caps[63]=data[5] switch {7=>59, 6=>27, 5=>11, _=>data[5]};
                            WriteUInt32LittleEndian(caps.AsSpan(64),d);
                        }
                        WriteUInt32LittleEndian(caps.AsSpan(4),Wire.Clock);
                        frames.Enqueue(Wire.Wrap(Wire.Capabilities,caps));
                        return;
                    }
                    frames.Enqueue(Wire.Wrap(Wire.Capabilities, [1, 1, 1, 3, 0x90, 0xd0, 3, 0, 0, 2, 255, 3]));
                    return;
                }
                if (data[1] == Wire.Stats)
                {
                    byte[] counters = new byte[44];
                    data.AsSpan(4,4).CopyTo(counters);
                    frames.Enqueue(Wire.Wrap(0xa4,counters));
                    return;
                }
                if (data[1] == Wire.Start)
                {
                    owner.Starts++;
                    state[0] = 1; state[1] = 2;
                    if (owner.StartError!=0) { state[1]=3; state[2]=owner.StartError; }
                    if (state.Length == 50)
                    {
                        Assert.Equal(14,count);
                        state[0] = 2;
                        WriteUInt32LittleEndian(state.AsSpan(44),Wire.Clock);
                        state[48] = data[11];
                        state[49] = data[12];
                    }
                    data.AsSpan(4, 4).CopyTo(state.AsSpan(4));
                    data.AsSpan(4, 4).CopyTo(state.AsSpan(8));
                    state[12] = data[8]; state[13] = data[9]; state[3] = data[10];
                    WriteUInt16LittleEndian(state.AsSpan(14), owner.ZeroQ8);
                }
                if (data[1] == Wire.Stop) state[1] = 1;
                frames.Enqueue(Wire.Wrap(Wire.State, state));
            }

            public override int Read(byte[] data, int offset, int count)
            {
                if (owner.PullCable) { owner.PullCable = false; throw new IOException("Disconnected"); }
                if (owner.PressOk)
                {
                    state[1] = 0; state[2] = 1;
                    frames.Enqueue(Wire.Wrap(Wire.State, state));
                }
                if (frames.Count == 0)
                {
                    Thread.Sleep(2);
                    var p = new byte[540];
                    p[0] = state[0];
                    WriteUInt16LittleEndian(p.AsSpan(2), 512);
                    state.AsSpan(4, 4).CopyTo(p.AsSpan(4));
                    state.AsSpan(4, 4).CopyTo(p.AsSpan(20));
                    WriteUInt64LittleEndian(p.AsSpan(8), first);
                    first += 512;
                    WriteUInt64LittleEndian(state.AsSpan(16), first);
                    WriteUInt32LittleEndian(p.AsSpan(536), Wire.Crc(p.AsSpan(0, 536)));
                    frames.Enqueue(Wire.Wrap(Wire.Data, p));
                }
                var bytes = frames.Dequeue();
                bytes.CopyTo(data, offset);
                return bytes.Length;
            }
        }
    }

    [Theory]
    [InlineData(6, 25, 1, "lag compression")]
    [InlineData(0, 2, 1, "sparse mask")]
    [InlineData(0, 2, 6, "FPGA switch failed")]
    [InlineData(0, 2, 0, "Select USB Streaming")]
    public async Task UnsupportedSessionNeverSendsStart(byte source, byte divisor, byte mode, string reason)
    {
        var scope = new FakeScope { NativeDivisor = mode == 1 ? divisor : (byte)25, ImageMode = mode };
        var link = new Link(scope, 3, 1, source, divisor) { AudioEnabled = false };
        using var cancel = new CancellationTokenSource(TimeSpan.FromSeconds(3));
        await Task.Run(() => link.Run(cancel.Token));
        Assert.False(cancel.IsCancellationRequested);
        Assert.Contains(reason, link.Status);
        Assert.Equal(0, scope.Starts);
    }

    [Theory]
    [InlineData(5, "block read")]
    [InlineData(6, "sequence")]
    [InlineData(7, "codec")]
    public async Task DistinguishDeviceErrors(byte reason, string expected)
    {
        var scope = new FakeScope { NativeDivisor = 25, StartError = reason };
        var link = new Link(scope, 3, 0, 0, 25) { AudioEnabled = false };
        using var cancel = new CancellationTokenSource(TimeSpan.FromSeconds(3));
        await Task.Run(() => link.Run(cancel.Token));
        Assert.False(cancel.IsCancellationRequested);
        Assert.Contains(expected, link.Status);
        Assert.False(link.CleanStop);
        Assert.Equal(0, link.Received);
    }

    static async Task Until(Func<bool> ready)
    {
        for (int i = 0; i < 500; i++)
        {
            if (ready()) return;
            await Task.Delay(10);
        }
        Assert.Fail("Timed out waiting for a session transition.");
    }

    [Theory]
    [InlineData(0, 0, 32768, 128.0)]
    [InlineData(0, 0, 32752, 127.9375)]
    [InlineData(0, 0, 0, null)]
    [InlineData(0, 0, 32746, null)]
    [InlineData(0, 0, 32769, null)]
    [InlineData(1, 0, 32768, null)]
    [InlineData(0, 1, 32768, null)]
    public async Task FactoryZeroIsOptionalAndDcOnly(byte ac, byte source, ushort q, double? expected)
    {
        var scope = new FakeScope { ZeroQ8 = q };
        var link = new Link(scope, 3, ac, source);
        using var cancel = new CancellationTokenSource(TimeSpan.FromSeconds(10));
        var job = Task.Run(() => link.Run(cancel.Token));
        try
        {
            await Until(() => link.Running);
            Assert.Equal(expected, link.FactoryZero);
        }
        finally
        {
            cancel.Cancel();
            await job;
        }
        Assert.Null(link.FactoryZero);
    }

    [Theory]
    [InlineData(2,false)]
    [InlineData(2,true)]
    [InlineData(5,false)]
    public async Task AutoCanLeaveGroupedCapabilityLayout(byte previous, bool legacy)
    {
        var scope = new FakeScope { NativeDivisor = 13, GroupSupport = true, LegacyGroups = legacy };
        var link = new Link(scope, 3, 0, 0, previous) { AudioEnabled = false, AutoDivisor = fw => (byte)fw };
        using var cancel = new CancellationTokenSource(TimeSpan.FromSeconds(5));
        var job = Task.Run(() => link.Run(cancel.Token));
        try
        {
            await Until(() => link.Running && link.Received>0);
            Assert.Equal(legacy ? 4 : 1,scope.GroupProbes);
            Assert.Equal(1,scope.Starts);
            Assert.Equal(Wire.Clock/13d,link.Rate);
        }
        finally
        {
            cancel.Cancel();
            await job;
        }
        Assert.True(link.CleanStop);
    }

    [Fact]
    public async Task ReconnectNegotiatesFreshNativeRate()
    {
        var scope = new FakeScope { NativeDivisor = 25 };
        var link = new Link(scope, 3, 0, 0) { AudioEnabled = false, AutoDivisor = fw => (byte)fw };
        using var cancel = new CancellationTokenSource(TimeSpan.FromSeconds(10));
        var job = Task.Run(() => link.Run(cancel.Token));
        try
        {
            await Until(() => link.Running && link.Received > 0 && link.Counters.Length == 10);
            Assert.Equal(500000d,link.Rate);
            uint initial = link.Session;
            scope.NativeDivisor = 14;
            scope.PullCable = true;
            await Until(() => link.Running && link.Session != initial && link.Received > 0);
            Assert.Equal(Wire.Clock / 14d,link.Rate);
            Assert.Equal(2,link.Version);
            Assert.Equal(0,link.Bad);
        }
        finally
        {
            cancel.Cancel();
            await job;
        }
        Assert.True(link.CleanStop);
        Assert.Equal(link.Received,link.FinalSamples);
    }

    [Fact]
    public async Task RecordingFailureLeavesMonitoringRunning()
    {
        var scope = new FakeScope();
        var link = new Link(scope, 3, 1, 0);
        using var cancel = new CancellationTokenSource(TimeSpan.FromSeconds(15));
        var job = Task.Run(() => link.Run(cancel.Token));
        string name = Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString());
        string occupied = name + ".u8";
        try
        {
            await Until(() => link.Running && link.Received > 0);
            await File.WriteAllTextAsync(occupied, "existing data");
            link.Record(name, link.Session);
            await Until(() => link.FileStatus.StartsWith("Recording error"));
            long seen = link.Received;
            await Until(() => link.Received > seen + 4096);
            Assert.True(link.Running);
            Assert.Equal(1, scope.Starts);
            Assert.Null(link.Writer);
            Assert.Equal("existing data", await File.ReadAllTextAsync(occupied));
        }
        finally
        {
            cancel.Cancel();
            await job;
            File.Delete(occupied);
        }
    }

    [Fact]
    public async Task ReconnectOnlyRestartsMonitoring()
    {
        var scope = new FakeScope { ZeroQ8 = 32752 };
        var link = new Link(scope, 3, 0, 0);
        using var cancel = new CancellationTokenSource(TimeSpan.FromSeconds(15));
        var job = Task.Run(() => link.Run(cancel.Token));
        string stem = Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString());
        try
        {
            await Until(() => link.Running && link.Received > 0);
            uint original = link.Session;
            link.Record(stem, original);
            long start = link.Received;
            await Until(() => link.Received > start + 4096);
            scope.WrongDevice = true;
            scope.PullCable = true;
            await Until(() => !link.Running && link.FileStatus.StartsWith("Interrupted"));
            await Until(() => link.Status.Contains("Wrong device"));
            Assert.Equal(1, scope.Starts);
            Assert.Null(link.FactoryZero);
            scope.ZeroQ8 = 0;
            scope.WrongDevice = false;
            await Until(() => link.Running && link.Received > 0 && link.Session != original);
            Assert.Null(link.Writer);
            Assert.Null(link.FactoryZero);
            using var header = System.Text.Json.JsonDocument.Parse(File.ReadLines(stem + ".jsonl").First());
            Assert.Equal(127.9375, header.RootElement.GetProperty("factoryZero").GetDouble());
            Assert.True(new FileInfo(stem + ".u8").Length > 0);
            Assert.Contains("Interrupted", File.ReadLines(stem + ".jsonl").Last());
            Assert.Contains("No speaker", link.AudioError);
            scope.PressOk = true;
            await job.WaitAsync(TimeSpan.FromSeconds(2));
            Assert.Equal(2, scope.Opens);
            Assert.False(link.Running);
            Assert.Equal("Stopped on scope", link.Status);
        }
        finally
        {
            cancel.Cancel();
            await job;
            File.Delete(stem + ".u8");
            File.Delete(stem + ".jsonl");
        }
    }
}