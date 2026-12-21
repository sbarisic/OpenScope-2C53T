using static System.Buffers.Binary.BinaryPrimitives;

namespace OpenScope.Streaming;

public interface IMonitor
{
    Stream Open();
    int SettleMs => 650;
    IDisposable Listen(AudioMonitor monitor, Func<float> volume, Action<string> failed);
}

public sealed class Link(IMonitor device, byte range, byte coupling, byte source)
{
    public volatile string Status = "Connecting";
    public volatile string AudioError = "";
    public volatile string FileStatus = "";
    public volatile bool Running;
    public volatile float Volume = 0.25f;
    public long Received, Missing, Bad, PatternErrors;
    public volatile int Throughput;
    public uint Session => id;
    volatile ushort zeroQ8;
    public double? FactoryZero
    {
        get
        {
            ushort q = zeroQ8;
            return q == 0 ? null : q / 256.0;
        }
    }
    public AudioMonitor? Monitor;
    public readonly object Gate = new();
    public readonly Queue<Block> Trace = new();
    public Recorder? Writer;
    uint id;
    ulong next;
    Task closing = Task.CompletedTask;
    public Task CloseFile(string why, ulong? position = null)
    {
        lock (Gate)
        {
            if (Writer == null) return closing;
            var w = Writer;
            Writer = null;
            FileStatus = "Saving…";
            closing = FinalizeFile(w, why, position ?? next);
            return closing;
        }
    }

    async Task FinalizeFile(Recorder w, string why, ulong end)
    {
        try
        {
            await w.Finish(why, end).ConfigureAwait(false);
            FileStatus = $"{why} · {w.RawPath}";
        }
        catch (Exception ex) { FileStatus = "Recording error · " + ex.GetBaseException().Message; }
    }

    public void Record(string stem, uint session)
    {
        lock (Gate)
        {
            if (!Running || session != id || Writer != null || !closing.IsCompleted) return;
            Writer = new(stem, id, range, coupling != 0, source, next, FactoryZero);
            FileStatus = Writer.RawPath;
        }
    }

    void Publish(Block block)
    {
        if (source != 0 && !Wire.PatternMatches(block)) Interlocked.Increment(ref PatternErrors);
        lock (Gate)
        {
            next = block.End;
            Trace.Enqueue(block);
            while (Trace.Count > 128) Trace.Dequeue();
            if (Writer?.Completion.IsFaulted == true) _ = CloseFile("Write failed");
            Writer?.Add(block);
        }
        Interlocked.Add(ref Received, block.Samples.Length);
        Interlocked.Add(ref Missing, (long)block.Gap);
        if (source != 3) Monitor!.Add(block);
    }

    public async Task Run(CancellationToken token)
    {
        bool first = true;
        while (!token.IsCancellationRequested)
        {
            try
            {
                using var port = device.Open();
                if (token.WaitHandle.WaitOne(device.SettleMs)) return;
                if (!Receive(port, token)) return;
            }
            catch (Exception ex)
            {
                Status = (first ? "Connection · " : "Reconnecting · ") + ex.Message;
            }
            finally
            {
                Running = false;
                await CloseFile(token.IsCancellationRequested ? "Saved" : "Interrupted");
            }
            first = false;
            if (token.WaitHandle.WaitOne(1000)) break;
        }
    }

    bool Receive(Stream port, CancellationToken token)
    {
        lock (Gate)
        {
            id = (uint)Random.Shared.Next(1, int.MaxValue);
            zeroQ8 = 0;
            Trace.Clear();
            next = 0;
        }
        var timeline = new Timeline(id);
        var parser = new FrameReader();
        var input = new byte[16384];
        Monitor = new();
        Received = Missing = Bad = PatternErrors = 0;
        Throughput = 0;
        IDisposable? sound = null;
        bool started = false, end = false;
        long measuredAt = 0, measuredSamples = 0;
        long last = Environment.TickCount64, ping = last;
        void Send(byte cmd)
        {
            var bytes = Wire.Request(cmd, id, range, coupling, source);
            port.Write(bytes, 0, bytes.Length);
        }
        void Handle(byte cmd, byte[] p)
        {
            if (end) return;
            if (cmd == 0x82)
            {
                if (p[0] == 8) throw new IOException("Previous session still active");
                Status = $"Scope rejected request ({p[0]})";
                end = true;
                return;
            }
            if (cmd == Wire.Capabilities && !started)
            {
                if (p[0] != 1 || p[2] != 1 || ReadUInt32LittleEndian(p.AsSpan(4)) != Wire.Rate ||
                    ReadUInt16LittleEndian(p.AsSpan(8)) != 512 || (p[3] & 1 << coupling) == 0 ||
                    (ReadUInt16LittleEndian(p.AsSpan(10)) & 1 << range) == 0)
                {
                    Status = "Incompatible CH1 stream or input range";
                    end = true;
                    return;
                }
                if (p[1] == 0) { Status = "Select USB Streaming on the scope"; end = true; return; }
                started = true;
                Send(Wire.Start);
            }
            else if (cmd == Wire.State && started && p[0] == 1 && ReadUInt32LittleEndian(p.AsSpan(4)) == id)
            {
                if (p[1] != 2)
                {
                    Running = false;
                    end = true;
                    Status = p[2] switch
                    {
                        0 => "Stopped",
                        1 => "Stopped on scope",
                        3 => "Stream timed out",
                        4 => "Check FPGA design, CH1 settings and SPI",
                        _ => $"Stream ended · reason {p[2]}"
                    };
                    ulong final = ReadUInt64LittleEndian(p.AsSpan(16));
                    if (final > timeline.Next) Interlocked.Add(ref Missing, (long)(final - timeline.Next));
                    _ = CloseFile(p[2] > 1 ? "Interrupted" : Status, final);
                    return;
                }
                if (ReadUInt32LittleEndian(p.AsSpan(8)) != id ||
                    p[12] != range || p[13] != coupling || p[3] != source)
                    throw new InvalidDataException("Input settings mismatch");
                // V1 STATE used to reserve both bytes as zero. A factory
                // midpoint can be at most half a DAC step below raw 128.
                // Minimum odd span 1201 gives round(100 * 256 / 1201) = 21.
                ushort q = ReadUInt16LittleEndian(p.AsSpan(14));
                zeroQ8 = source == 0 && coupling == 0 && q is >= 32747 and <= 32768
                    ? q : (ushort)0;
                if (!Running)
                {
                    Status = source == 0 ? "Monitoring CH1" : "Test pattern";
                    Running = true;
                    measuredAt = last = Environment.TickCount64;
                }
            }
            else if (cmd == Wire.Data && Running && timeline.Accept(p) is Block b)
            {
                last = Environment.TickCount64;
                Publish(b);
                if (last - measuredAt >= 1000)
                {
                    Throughput = (int)((Received - measuredSamples) * 1000 / (last - measuredAt));
                    measuredAt = last;
                    measuredSamples = Received;
                }
            }
        }
        try
        {
            AudioError = "";
            try
            {
                if (source != 3) sound = device.Listen(Monitor, () => Volume, message => AudioError = "Audio stopped · " + message);
            }
            catch (Exception ex) { AudioError = "Audio unavailable · " + ex.Message; }
            last = ping = Environment.TickCount64;
            Send(Wire.Caps);
            while (!token.IsCancellationRequested && !end)
            {
                int n;
                try { n = port.Read(input, 0, input.Length); }
                catch (TimeoutException) { n = 0; }
                parser.Feed(input.AsSpan(0, n), Handle);
                Bad = parser.BadFrames + timeline.Rejected;
                long now = Environment.TickCount64;
                if (end) break;
                if (now - last > 1800) throw new IOException("No sample data");
                if (now - ping >= 500)
                {
                    if (!started) Send(Wire.Caps);
                    else if (!Running) Send(Wire.Start);
                    else Send(Wire.Status);
                    ping = now;
                }
            }
            if (token.IsCancellationRequested && started && !end)
            {
                Send(Wire.Stop);
                long until = Environment.TickCount64 + 250;
                while (!end && Environment.TickCount64 < until)
                {
                    try { parser.Feed(input.AsSpan(0, port.Read(input, 0, input.Length)), Handle); }
                    catch (TimeoutException) { break; }
                }
            }
            return false;
        }
        finally
        {
            Running = false;
            zeroQ8 = 0;
            sound?.Dispose();
        }
    }
}
