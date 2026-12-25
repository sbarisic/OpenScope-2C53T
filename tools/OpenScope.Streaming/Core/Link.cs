using static System.Buffers.Binary.BinaryPrimitives;

namespace OpenScope.Streaming;

public interface IMonitor
{
    Stream Open();
    int SettleMs => 650;
    bool ModeChanged(Stream port, bool opening) => false;
    IDisposable Listen(AudioMonitor monitor, Func<float> volume, Action<string> failed);
}

public sealed class Link(IMonitor device, byte range, byte coupling, byte source, byte divisor = 50)
{
    RadioTuning tuning;
    public RadioTuning Tuning
    {
        get { lock (Gate) return tuning; }
        init => tuning=value;
    }

    public bool TryTune(double carrierHz)
    {
        lock (Gate)
        {
            var next=tuning with { CarrierHz=carrierHz };
            // Auto can return to 250 kS/s on reconnect.
            if (!Running || tuning.Mode==AudioMode.Direct ||
                !next.ValidFor(AutoDivisor!=null ? Wire.Rate : Rate)) return false;
            if (next!=tuning)
            {
                Monitor?.Retune(next);
                tuning=next;
            }
            return true;
        }
    }

    public volatile string Status = "Connecting";
    public volatile string AudioError = "";
    public volatile string FileStatus = "";
    public volatile bool Running;
    public volatile float Volume = 0.25f;
    public long Received, Missing, Bad, PatternErrors;
    public volatile int Throughput, DataBytesPerSecond;
    public long DataBytes, GroupedBlocks, RepeatBlocks, StepBlocks, SlopeBlocks, RepackedBlocks;
    public volatile bool TraceEnabled = true, AudioEnabled = true;
    public double Rate => (double)Wire.Clock / divisor * (source == 3 ? 1.2 : 1);
    public byte Divisor => divisor;
    public volatile uint BuildToken;
    public Func<uint, byte>? AutoDivisor;
    public volatile bool CleanStop;
    public volatile byte Version;
    public volatile uint[] Counters = [];
    public volatile string Profile = "";
    public long LastRead, WorstReadMs, LatestTrace;
    public int WriterPeak;
    public long DiskLoss, SourceLoss, QueueLoss, DeviceFaults, FinalSamples;
    public volatile bool WriterFailed;
    public bool ExitedOnDevice { get; private set; }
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
    public volatile AudioMonitor? Monitor;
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
            WriterPeak = w.PeakBacklog;
            Interlocked.Add(ref DiskLoss, w.QueueDrops);
            FileStatus = $"{why} · {w.RawPath}";
        }
        catch (Exception ex) { WriterFailed = true; FileStatus = "Recording error · " + ex.GetBaseException().Message; }
    }

    public void Record(string stem, uint session)
    {
        lock (Gate)
        {
            if (!Running || session != id || Writer != null || !closing.IsCompleted) return;
            Writer = new(stem, id, range, coupling != 0, source, next, FactoryZero, divisor, Version, Profile);
            FileStatus = Writer.RawPath;
        }
    }

    void Publish(Block block)
    {
        if (source != 0 && !Wire.PatternMatches(block, source)) Interlocked.Increment(ref PatternErrors);
        lock (Gate)
        {
            next = block.End;
            if (Writer?.Completion.IsFaulted == true) _ = CloseFile("Write failed");
            Writer?.Add(block);
            if (TraceEnabled)
            {
                Trace.Enqueue(block);
                while (Trace.Count > Math.Ceiling(Rate / (4 * Wire.Samples)) + 1) Trace.Dequeue();
                LatestTrace = Environment.TickCount64;
            }
            else Trace.Clear();
        }
        Interlocked.Add(ref Received, block.Samples.Length);
        Interlocked.Add(ref Missing, (long)block.Gap);
        if (AudioEnabled && source != 3) Monitor?.Add(block);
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
                if (device.ModeChanged(port,true) || !Receive(port, token)) return;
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
        Version = 0;
        CleanStop = false;
        Counters = [];
        LastRead = WorstReadMs = LatestTrace = DiskLoss = 0;
        SourceLoss = QueueLoss = DeviceFaults = FinalSamples = 0;
        WriterPeak = 0;
        WriterFailed = false;
        Monitor = null;
        Received = Missing = Bad = PatternErrors = 0;
        Throughput = DataBytesPerSecond = 0;
        DataBytes = GroupedBlocks = RepeatBlocks = StepBlocks = SlopeBlocks = RepackedBlocks = 0;
        IDisposable? sound = null;
        bool started = false, end = false;
        long measuredAt = 0, measuredSamples = 0, measuredBytes = 0;
        long last = Environment.TickCount64, ping = last;
        byte probe = 2, codecs = 1, groupFormats = 59;
        bool tryGroups = source == 0, grouped = false;
        bool WantGroups() => tryGroups && divisor is 2 or >=5 and <=11;
        void Send(byte cmd)
        {
            var bytes = Wire.Request(cmd, id, range, coupling, source, started ? Version : probe, divisor, codecs,
                started ? grouped : WantGroups(), groupFormats);
            port.Write(bytes, 0, bytes.Length);
        }
        void Handle(byte cmd, byte[] p)
        {
            if (end) return;
            if (cmd == 0x82)
            {
                if (!started && probe==2 && WantGroups() && divisor==2 && groupFormats is 59 or 27 or 11)
                {
                    // Older V2 devices may only support a subset of A6.
                    groupFormats=groupFormats switch { 59=>27, 27=>11, _=>(byte)3 };
                    Send(Wire.Caps);
                    return;
                }
                if (!started && probe==2 && WantGroups()) { tryGroups=false; Send(Wire.Caps); return; }
                if (!started && probe == 2) { probe = 1; Send(Wire.Caps); return; }
                if (p[0] == 8) throw new IOException("Previous session still active");
                Status = $"Scope rejected request ({p[0]})";
                end = true;
                return;
            }
            if (cmd == Wire.Capabilities && !started)
            {
                // A failed or changing image deliberately omits the fast
                // divisors. Report that state before checking the rate.
                if (p[1] == 0) { Status = "Select USB Streaming on the scope"; end = true; return; }
                if (p[1] == 6) { Status = "FPGA switch failed. Exit streaming and retry."; end = true; return; }
                if (p[1] is 4 or 5) throw new IOException("Switching FPGA image");
                BuildToken = p[0] == 2 && p.Length >= 19 ? ReadUInt32LittleEndian(p.AsSpan(p.Length-4)) : 0;
                // Auto is keyed by the newly connected firmware. A change
                // can move into or out of a grouped capability reply. Ask
                // for the selected rate before interpreting the extra byte.
                byte requested = divisor;
                if (AutoDivisor != null) divisor = AutoDivisor(BuildToken);
                if (probe == 2 && p[0] == 2 && divisor!=requested)
                {
                    Send(Wire.Caps);
                    return;
                }
                bool legacy = p[0] == 1 && p.Length == 12 && divisor == 50 &&
                    ReadUInt32LittleEndian(p.AsSpan(4)) == Wire.Rate;
                grouped = WantGroups() && divisor==requested && p[0]==2 &&
                    p.Length==68 && p[13]==49 && p[12]==255 &&
                    (divisor==2 ? p[63] is 1 or 3 || (p[63] is 11 or 27 or 59 && (p[63]&groupFormats)==p[63]) : p[63]==4);
                if (grouped) groupFormats=p[63];
                bool native = p[0] == 2 && p.Length >= 19 && p.Length == (grouped ? 19 : 18) + p[13] &&
                    ReadUInt32LittleEndian(p.AsSpan(4)) == Wire.Clock && (p[12] & 1) != 0 &&
                    divisor is >= 2 and <= 50 && p.AsSpan(14,p[13]).Contains(divisor);
                if ((!legacy && !native) || p[2] != 1 ||
                    ReadUInt16LittleEndian(p.AsSpan(8)) != 512 || (p[3] & 1 << coupling) == 0 ||
                    (ReadUInt16LittleEndian(p.AsSpan(10)) & 1 << range) == 0)
                {
                    Status = "Incompatible CH1 stream or input range";
                    end = true;
                    return;
                }
                if (divisor == 2 && (!native || (p[12] & 127) != 127))
                { Status = "6.25 MS/s requires the sparse mask codec"; end = true; return; }
                if (source == 4 && (!native || (p[12] & 2) == 0 || !p.AsSpan(14,p[13]).Contains((byte)5)))
                { Status = "FPGA runs test requires the extended streaming image"; end = true; return; }
                if (source == 5 && (!native || (p[12] & 15) != 15))
                { Status = "Triangle test requires FPGA prediction"; end = true; return; }
                if (source == 6 && (!native || (p[12] & 63) != 63))
                { Status = "Packed ramp requires lag compression"; end = true; return; }
                Version = p[0];
                UpdateAudio();
                if (native) codecs = p[12];
                started = true;
                Send(Wire.Start);
            }
            else if (cmd == Wire.Counters && Version == 2 && ReadUInt32LittleEndian(p) == id)
            {
                Counters = Enumerable.Range(1,10).Select(i => ReadUInt32LittleEndian(p.AsSpan(i*4))).ToArray();
            }
            else if (cmd == Wire.State && started && ReadUInt32LittleEndian(p.AsSpan(4)) == id)
            {
                if (p[0] != Version || ReadUInt32LittleEndian(p.AsSpan(8)) != id ||
                    (Version == 1 ? p.Length != 44 : p.Length != (grouped ? 51 : 50) || (grouped && p[50]!=groupFormats) ||
                     ReadUInt32LittleEndian(p.AsSpan(44)) != Wire.Clock || p[48] != divisor || p[49] != codecs))
                    throw new InvalidDataException("Session or rate mismatch");
                SourceLoss = ReadInt64LittleEndian(p.AsSpan(24));
                QueueLoss = ReadInt64LittleEndian(p.AsSpan(32));
                DeviceFaults = ReadUInt32LittleEndian(p.AsSpan(40));
                if (p[1] != 2)
                {
                    Running = false;
                    end = true;
                    ExitedOnDevice = p[2] == 1;
                    Status = p[2] switch
                    {
                        0 => "Stopped",
                        1 => "Stopped on scope",
                        3 => "Stream timed out",
                        4 => "Check FPGA design, CH1 settings and SPI",
                        5 => "FPGA block read failed. Check SPI or the block header.",
                        6 => "FPGA block sequence jumped outside the timing limit.",
                        7 => "FPGA used a codec the monitor did not request.",
                        _ => $"Stream ended · reason {p[2]}"
                    };
                    ulong final = ReadUInt64LittleEndian(p.AsSpan(16));
                    FinalSamples = (long)final;
                    CleanStop = p[2] == 0 && final == timeline.Next;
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
                if (Version == 2 && !token.IsCancellationRequested) Send(Wire.Stats);
            }
            else if (cmd is Wire.Data or Wire.Compact or Wire.Group && Running)
            {
                if (cmd==Wire.Group)
                {
                    if (!grouped) throw new InvalidDataException("Unnegotiated group");
                    var blocks=timeline.AcceptGroup(p,groupFormats);
                    if (blocks.Length==0) return;
                    foreach (var block in blocks) Publish(block);
                    GroupedBlocks+=blocks.Length;
                }
                else
                {
                    bool compact = cmd == Wire.Compact;
                    if ((compact && p[4] >> 4 == 15 && (codecs&128)==0) ||
                        (compact && (p[4]&128)!=0 && (codecs&64)==0) ||
                        (compact && p[4] >> 4 == 7 && (codecs & 32) == 0) ||
                        (compact && (p[4] & 0x40) != 0 && (codecs & 16) == 0) ||
                        (compact && (p[4] & 0x30) != 0 && (codecs & 8) == 0) ||
                        compact != ((codecs & 4) != 0) || (!compact && p[0] != Version) ||
                        ((p[compact ? 4 : 1] & 8) != 0 && (codecs & 2) == 0))
                        throw new InvalidDataException("Unnegotiated DATA");
                    if (timeline.Accept(p, compact) is not Block b) return;
                    if ((b.Flags & 8) != 0)
                    {
                        if ((b.Flags & 64) != 0) RepackedBlocks++;
                        else if ((b.Flags & 32) != 0) SlopeBlocks++;
                        else if ((b.Flags & 16) != 0) StepBlocks++;
                        else RepeatBlocks++;
                    }
                    Publish(b);
                }
                last = Environment.TickCount64;
                DataBytes += p.Length + 5;
                if (last - measuredAt >= 1000)
                {
                    Throughput = (int)((Received - measuredSamples) * 1000 / (last - measuredAt));
                    DataBytesPerSecond = (int)((DataBytes - measuredBytes) * 1000 / (last - measuredAt));
                    measuredAt = last;
                    measuredSamples = Received;
                    measuredBytes = DataBytes;
                }
            }
        }
        bool listening = false;
        Task audioChange = Task.CompletedTask;
        void UpdateAudio()
        {
            bool desired = AudioEnabled && source != 3;
            if (listening == desired) return;
            listening = desired;
            void Change()
            {
                try
                {
                    sound?.Dispose();
                    sound = null;
                    Monitor = null;
                    if (!desired) return;
                    AudioError = "";
                    var initial=Tuning;
                    var monitor = new AudioMonitor(Rate,initial);
                    sound = device.Listen(monitor, () => Volume, message => AudioError = "Audio stopped · " + message);
                    lock (Gate)
                    {
                        // The carrier can change while Listen starts the endpoint.
                        if (initial!=tuning) monitor.Retune(tuning);
                        Monitor = monitor;
                    }
                }
                catch (Exception ex) { AudioError = "Audio unavailable · " + ex.Message; }
            }
            // Prepare the initial endpoint before START. Later endpoint
            // changes must never stall serial reads during a recording.
            if (!started) Change();
            else audioChange = audioChange.ContinueWith(_ => Change(), TaskScheduler.Default);
        }
        try
        {
            AudioError = "";
            last = ping = Environment.TickCount64;
            Send(Wire.Caps);
            while (!token.IsCancellationRequested && !end)
            {
                if (started) UpdateAudio();
                int n;
                try { n = port.Read(input, 0, input.Length); }
                catch (TimeoutException) { n = 0; }
                if (n > 0) {
                    var stamp = Environment.TickCount64;
                    if (LastRead != 0 && Running) WorstReadMs = Math.Max(WorstReadMs, stamp - LastRead);
                    LastRead = stamp;
                }
                parser.Feed(input.AsSpan(0, n), Handle);
                Bad = parser.BadFrames + timeline.Rejected;
                long now = Environment.TickCount64;
                if (end) break;
                if (now - last > 1800) throw new IOException("No sample data");
                if (now - ping >= 500)
                {
                    if (!started) { probe = 1; Send(Wire.Caps); }
                    else if (!Running) Send(Wire.Start);
                    else {
                        Send(Wire.Status);
                    }
                    ping = now;
                }
            }
            if (token.IsCancellationRequested && started && !end)
            {
                Send(Wire.Stop);
                long until = Environment.TickCount64 + 500;
                bool retried = false;
                while (!end && Environment.TickCount64 < until)
                {
                    try { parser.Feed(input.AsSpan(0, port.Read(input, 0, input.Length)), Handle); }
                    catch (TimeoutException) { }
                    if (!end && !retried && Environment.TickCount64 >= until - 300)
                    {
                        Send(Wire.Stop);
                        retried = true;
                    }
                }
            }
            Bad = parser.BadFrames + timeline.Rejected;
            return false;
        }
        finally
        {
            Running = false;
            zeroQ8 = 0;
            audioChange.GetAwaiter().GetResult();
            sound?.Dispose();
        }
    }
}
