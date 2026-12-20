using Xunit;
using static System.Buffers.Binary.BinaryPrimitives;

namespace OpenScope.Streaming;

// Loop the real host state machine through a deterministic device. No COM
// ports, Windows audio endpoints or physical buttons are involved.
public sealed class SessionTests
{
    sealed class FakeScope : IMonitor
    {
        public int Opens, Starts;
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
            readonly byte[] state = new byte[44];
            ulong first;
            public override void Write(byte[] data, int offset, int count)
            {
                if (data[1] == Wire.Caps)
                {
                    frames.Enqueue(Wire.Wrap(Wire.Capabilities, [1, 1, 1, 3, 0x90, 0xd0, 3, 0, 0, 2, 255, 3]));
                    return;
                }
                if (data[1] == Wire.Start)
                {
                    owner.Starts++;
                    state[0] = 1; state[1] = 2;
                    data.AsSpan(4, 4).CopyTo(state.AsSpan(4));
                    data.AsSpan(4, 4).CopyTo(state.AsSpan(8));
                    state[12] = data[8]; state[13] = data[9];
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
                    p[0] = 1;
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

    static async Task Until(Func<bool> ready)
    {
        for (int i = 0; i < 500; i++)
        {
            if (ready()) return;
            await Task.Delay(10);
        }
        Assert.Fail("Timed out waiting for a session transition.");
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
        var scope = new FakeScope();
        var link = new Link(scope, 3, 1, 0);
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
            scope.WrongDevice = false;
            await Until(() => link.Running && link.Received > 0 && link.Session != original);
            Assert.Null(link.Writer);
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