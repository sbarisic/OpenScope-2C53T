using static System.Buffers.Binary.BinaryPrimitives;
using System.Globalization;

namespace OpenScope.Streaming;

public enum MeterKind : byte
{
    Value, Function, Hold, Resume, Overload, Invalid, Stale, Contact, Open, Break,
    HistoryLoss, RxLoss, Threshold, Fast, Switching, Unconfirmed,
    Disconnect, Reconnect, Overwrite, Start, End, Interlock
}

public readonly record struct MeterPoint(long Ms, long Sequence, long Segment, byte Mode,
    MeterKind Kind, int Detail = 0, byte Unit = 0, byte Places = 0, uint Tick = 0, uint Boot = 0, uint Generation = 0, GuardEvent? Guard = null)
{
    public static readonly string[] Functions = ["DC voltage","AC voltage","DC current (mA)","DC current (A)",
        "AC current (mA)","AC current (A)","Resistance","Continuity"];
    public static readonly string[] Units = ["V", "mV", "A", "mA", "Ω", "kΩ", "MΩ", "µA"];
    static readonly double[] Scale = [1, .001, 1, .001, 1, 1000, 1e6, .000001];
    public static string Function(int id) => id is >= 0 and < 8 ? Functions[id] : id == 255 ? "Outside meter" : "Unsupported function";
    public static string BaseUnit(int id) => id < 2 ? "V" : id < 6 ? "A" : "Ω";
    public double Value => Detail / Math.Pow(10, Places);
    public double Normalized => Value * Scale[Unit];
    public string Label => Kind switch
    {
        MeterKind.Interlock => Guard?.Label ?? "Interlock",
        MeterKind.Value => Value.ToString("F" + Places, CultureInfo.InvariantCulture) + " " + Units[Unit],
        MeterKind.Overload => "OL",
        MeterKind.Overwrite or MeterKind.HistoryLoss or MeterKind.RxLoss => $"{Kind} · {Detail} missed",
        MeterKind.Function => Function(Mode),
        MeterKind.Switching => "Switching · " + Function(Mode),
        _ => Kind.ToString()
    };
    public bool Gap => Kind is MeterKind.Overload or MeterKind.Invalid or MeterKind.Stale or
        MeterKind.HistoryLoss or MeterKind.RxLoss or MeterKind.Disconnect or MeterKind.Overwrite or
        MeterKind.Switching or MeterKind.Unconfirmed or MeterKind.Reconnect or MeterKind.Interlock;
}

public sealed record MeterBatch(uint Boot, uint Now, uint Next, uint Generation, uint Request, byte Result,
    byte Mode, byte Flags, uint Lost, MeterPoint[] Points)
{
    public bool Ready => (Flags & 1) != 0 && Mode < 8;
    public static MeterBatch Read(Stream stream, byte cmd, uint boot, uint arg = 0, uint generation = 0, byte mode = 0)
    {
        Span<byte> p = stackalloc byte[13];
        WriteUInt32LittleEndian(p, boot);
        WriteUInt32LittleEndian(p[4..], arg);
        WriteUInt32LittleEndian(p[8..], generation);
        p[12] = mode;
        var packet = Wire.Wrap(cmd, p[..(cmd == 0x2b ? 4 : cmd == 0x2c ? 8 : 13)]);
        stream.Write(packet, 0, packet.Length);
        // One request at a time. Never interpret a partial or late acknowledgement as a reading.
        byte[] frame = new byte[229];
        int skip = 0;
        while (stream.ReadByte() != 0xaa)
            if (++skip > 512) throw new InvalidDataException("Missing meter frame");
        stream.ReadExactly(frame, 1, 3);
        int n = ReadUInt16BigEndian(frame.AsSpan(2));
        if (n > 224) throw new InvalidDataException("Meter frame too long");
        stream.ReadExactly(frame, 4, n + 1);
        byte xor = 0;
        for (int i = 1; i < 5 + n; i++) xor ^= frame[i];
        if (xor != 0) throw new InvalidDataException("Meter checksum failed");
        if (frame[1] == 0x82 && cmd == 0x2b)
            throw new NotSupportedException("Filtered logging needs the new guest-stream firmware in Multimeter mode.");
        if (frame[1] != cmd + 0x6a) throw new InvalidDataException("Meter request rejected");
        var b = Parse(frame.AsSpan(4, n));
        if (cmd != 0x2c && (b.Points.Length != 0 || b.Lost != 0)) throw new InvalidDataException("Unexpected meter records");
        if (cmd != 0x2b && boot != b.Boot) throw new InvalidDataException("Meter session changed");
        if (cmd == 0x2c && b.Next != unchecked(arg + b.Lost + (uint)b.Points.Length))
            throw new InvalidDataException("Meter cursor mismatch");
        return b;
    }

    public static MeterBatch Parse(ReadOnlySpan<byte> b)
    {
        if (b.Length < 32 || ReadUInt32LittleEndian(b[4..]) == 0 || b[0] != 1 || b[28] > 8 || b.Length != 32 + 20 * b[28] || b[31] != 1 ||
           b[29] != 255 || b[3] > 5) throw new InvalidDataException("Unsupported meter response");
        uint boot = ReadUInt32LittleEndian(b[4..]), now = ReadUInt32LittleEndian(b[16..]),
            first = ReadUInt32LittleEndian(b[20..]);
        var points = new MeterPoint[b[28]];
        for (int i = 0; i < points.Length; i++)
        {
            var v = b[(32 + 20 * i)..];
            uint seq = ReadUInt32LittleEndian(v);
            if (seq != unchecked(first + (uint)i) || v[17] > (byte)MeterKind.Unconfirmed ||
               v[18] >= 8 || v[19] > 6 || (v[17] == 0 && v[16] >= 8))
                throw new InvalidDataException("Invalid meter record");
            points[i] = new(0, seq, 0, v[16], (MeterKind)v[17], ReadInt32LittleEndian(v[12..]),
                v[18], v[19], ReadUInt32LittleEndian(v[4..]), boot, ReadUInt32LittleEndian(v[8..]));
        }
        return new(boot, now, unchecked(first + b[28]), ReadUInt32LittleEndian(b[8..]),
            ReadUInt32LittleEndian(b[12..]), b[3], b[1], b[2], ReadUInt32LittleEndian(b[24..]), points);
    }
}

// One worker owns the port. No UI thread or file writer waits inside a serial exchange.
public sealed class MeterSession(IMonitor monitor, string serial)
{
    readonly object gate = new();
    readonly Queue<MeterPoint> recent = new();
    readonly System.Diagnostics.Stopwatch time = System.Diagnostics.Stopwatch.StartNew();
    public readonly DateTimeOffset Started = DateTimeOffset.UtcNow;
    public volatile MeterBatch? State;
    public volatile GuardBatch? Interlock;
    GuardEvent? cancellation;
    public void CancelInterlock()
    {
        lock (gate)
            if (Online && Interlock is { Active: true, Remote: true } g) cancellation = g.State;
    }
    public volatile string Status = "Connecting…", FileStatus = "";
    public volatile bool Online;
    public long Elapsed => time.ElapsedMilliseconds;
    long segment, sequence, revision, gaps;
    Task closing = Task.CompletedTask;
    public long Gaps => Interlocked.Read(ref gaps);
    byte current = 255;
    uint gen, boot;
    long anchorFloor;
    MeterStore? store;
    (byte mode, uint gen, uint id)? pending;
    public long Revision => Interlocked.Read(ref revision);
    public long Segment { get { lock (gate) return segment; } }
    public MeterStore? Store { get { lock (gate) return store; } }
    public MeterPoint[] Recent() { lock (gate) return recent.ToArray(); }

    public void Select(byte mode, uint expected, uint? expectedBoot = null)
    {
        lock (gate)
        {
            if (!Online || State is not { Mode: < 8 } s || s.Generation != expected || (expectedBoot.HasValue && expectedBoot != s.Boot) || mode > 7 ||
                pending != null || s.Result is 1 or 2) throw new InvalidOperationException("Meter changed or busy. Check the function.");
            if (Interlock is { Active: true } || (mode >= 2 && Interlock == null))
                throw new InvalidOperationException("Protected functions require idle interlock firmware.");
            pending = (mode, expected, (uint)Random.Shared.Next(1, int.MaxValue));
        }
    }

    public void StartFile(string path)
    {
        lock (gate)
        {
            if (!closing.IsCompleted || store != null || !Online || State is not { Ready: true } s || s.Mode != current || s.Generation != gen || s.Result is 1 or 2)
                throw new InvalidOperationException("Wait for a confirmed meter function.");
            Interlocked.Exchange(ref gaps, 0);
            long start = Elapsed;
            store = new MeterStore(path, serial, Started, start);
            FileStatus = path;
            Add(new(start, -1, segment, current, MeterKind.Start, Tick: s.Now, Boot: s.Boot, Generation: gen));
            if ((s.Flags & 4) != 0) Mark(MeterKind.Hold);
            if (current == 7)
            {
                Mark((s.Flags & 2) != 0 ? MeterKind.Fast : MeterKind.Threshold);
                Mark((s.Flags & 16) != 0 ? MeterKind.Contact : MeterKind.Open);
            }
        }
    }
    public async Task StopFile()
    {
        MeterStore? f;
        lock (gate)
        {
            f = store;
            if (f != null)
            {
                Mark(MeterKind.End);
                store = null;
                closing = f.Finish();
            }
        }
        await closing;
        if (f != null && Store == null) FileStatus = f.Error ?? "Saved " + f.Path;
    }
    bool guardGap;
    void Add(MeterPoint point)
    {
        if (point.Kind is MeterKind.Disconnect or MeterKind.Reconnect or MeterKind.Value ||
            point.Guard is { Phase: GuardPhase.Idle }) guardGap = false;
        if (!guardGap && point.Guard is { Phase: GuardPhase.DC or GuardPhase.AC or GuardPhase.Confirm or GuardPhase.Blocked })
        {
            guardGap = true;
            Interlocked.Increment(ref gaps);
        }
        if (point.Kind is MeterKind.HistoryLoss or MeterKind.RxLoss or MeterKind.Disconnect or MeterKind.Overwrite)
            Interlocked.Increment(ref gaps);
        recent.Enqueue(point);
        while (recent.Count > 2048) recent.Dequeue();
        if (store is { } f && !f.Write(point))
        {
            FileStatus = $"Recording stopped after {f.Committed} rows. {f.Error}";
            store = null;
            closing = f.Finish();
        }
        Interlocked.Increment(ref revision);
    }
    void Mark(MeterKind kind, int n = 0) =>
        Add(new(Elapsed, -1, segment, current, kind, n, Boot: boot, Generation: gen));

    void EnsureSegment(byte m, uint generation, uint id, bool reconnect)
    {
        if (m >= 8) return;
        if (current != m || (!reconnect && (gen != generation || id != boot)))
        {
            ++segment;
            current = m;
        }
        gen = generation;
        boot = id;
    }

    internal void Accept(MeterBatch b, long now, bool initial, GuardBatch? interlock = null)
    {
        lock (gate)
        {
            if (initial)
            {
                anchorFloor = Elapsed;
                if (b.Ready) EnsureSegment(b.Mode, b.Generation, b.Boot, boot != b.Boot);
                if (Online == false && recent.Count > 0) Mark(MeterKind.Reconnect);
                if (b.Mode < 8 && b.Ready)
                {
                    Mark(MeterKind.Function);
                    if ((b.Flags & 4) != 0) Mark(MeterKind.Hold);
                    if (b.Mode == 7)
                    {
                        Mark((b.Flags & 2) != 0 ? MeterKind.Fast : MeterKind.Threshold);
                        Mark((b.Flags & 16) != 0 ? MeterKind.Contact : MeterKind.Open);
                    }
                }
            }
            Interlock = interlock;
            if (interlock is { Lost: > 0 }) Mark(MeterKind.Overwrite, (int)Math.Min(int.MaxValue, interlock.Lost));
            if (b.Lost > 0) Mark(MeterKind.Overwrite, (int)Math.Min(int.MaxValue, b.Lost));
            IEnumerable<MeterPoint> pendingRows = b.Points;
            if (interlock is { Events.Length: > 0 })
                pendingRows = pendingRows.Concat(interlock.Events.Select(e => new MeterPoint(0, 0, 0, b.Mode,
                    MeterKind.Interlock, Tick: e.Tick, Boot: b.Boot, Generation: b.Generation, Guard: e)))
                    .OrderBy(x => unchecked((int)(x.Tick - b.Now)));
            foreach (var p in pendingRows)
            {
                if (p.Mode < 8 && p.Kind is MeterKind.Function or MeterKind.Value or MeterKind.Overload or MeterKind.Open or MeterKind.Contact or MeterKind.Break)
                    EnsureSegment(p.Mode, p.Generation, p.Boot, false);
                // Receive ticks can precede a later-published contact marker. Keep source time.
                long ms = Math.Clamp(now - unchecked((int)(b.Now - p.Tick)), anchorFloor, Elapsed);
                if (store != null) ms = Math.Max(ms, store.StartMs);
                Add(p with { Ms = ms, Segment = segment, Sequence = ++sequence, Mode = p.Guard == null ? p.Mode : current });
            }
            State = b;
            Online = true;
            Status = interlock is { Active: true } ? interlock.State.Label :
                b.Mode >= 8 ? "Select a supported function in Multimeter on the device" :
                b.Result == 4 ? "Request rejected · check the handheld" :
                b.Result == 5 ? "Switch unconfirmed · check the handheld" :
                !b.Ready || b.Result is 1 or 2 ? "Switching or waiting for confirmation…" :
                $"Connected  ·  {MeterPoint.Function(b.Mode)}";
            if (interlock == null) Status += " · No voltage interlock";
            else if (interlock.ConfigFault) Status += " · Settings fault · voltage only";
            else if (!interlock.Enabled) Status += " · Voltage checks off";
            else Status += interlock.Verified ? " · Voltage checks on" : " · Checks on · validation only";
            if (store?.Error is { } error) { FileStatus = $"Recording stopped after {store.Committed} rows. {error}"; store = null; }
        }
    }

    public void Run(CancellationToken token, bool retainRecording = false, IMonitor? connection = null)
    {
        var device = connection ?? monitor;
        try
        {
            while (!token.IsCancellationRequested)
            {
                try
                {
                    using var io = device.Open();
                    if (token.WaitHandle.WaitOne(device.SettleMs)) break;
                    if (device.ModeChanged(io, true)) return;
                    var state = MeterBatch.Read(io, 0x2b, (uint)Random.Shared.Next(1, int.MaxValue));
                    uint cursor = state.Next, tick = state.Now;
                    long anchor = Elapsed;
                    GuardBatch? guard;
                    try { guard = GuardBatch.Read(io); }
                    catch (NotSupportedException) { guard = null; }
                    Accept(state, anchor, true, guard);
                    while (!token.IsCancellationRequested)
                    {
                        (byte mode, uint gen, uint id)? request;
                        GuardEvent? stop;
                        lock (gate) { request = pending; pending = null; stop = cancellation; cancellation = null; }
                        if (guard != null)
                        {
                            uint intent = request is { mode: >= 2 } next && stop == null ? next.id : 0;
                            try { guard = GuardBatch.Read(io, guard.Next, stop, intent); }
                            catch (NotSupportedException) when (stop != null) { guard = GuardBatch.Read(io, guard.Next); }
                        }
                        if (request is { } r && guard is not { Active: true } && stop == null)
                        {
                            if (token.IsCancellationRequested) break;
                            var ack = MeterBatch.Read(io, 0x2d, state.Boot, r.id, r.gen, r.mode);
                            if (ack.Request != r.id) throw new InvalidDataException("Stale function response");
                        }
                        var b = MeterBatch.Read(io, 0x2c, state.Boot, cursor);
                        cursor = b.Next;
                        anchor += unchecked(b.Now - tick);
                        tick = b.Now;
                        Accept(b, anchor, false, guard);
                        if (b.Mode == 255 && device.ModeChanged(io, false)) return;
                        if (b.Points.Length < 8 && token.WaitHandle.WaitOne(120)) break;
                    }
                }
                catch (NotSupportedException e)
                {
                    if (Store == null) { Status = e.Message; break; }
                    // The streaming image may reject meter commands during a reconnect.
                    Status = "Waiting for Multimeter on the same scope";
                    token.WaitHandle.WaitOne(900);
                }
                catch (Exception e) when (e is IOException or InvalidDataException or TimeoutException or UnauthorizedAccessException or InvalidOperationException)
                {
                    lock (gate)
                    {
                        if (Online) Mark(MeterKind.Disconnect);
                        Online = false; pending = null; cancellation = null; Interlock = null;
                        Status = "Reconnecting · " + e.Message;
                    }
                    token.WaitHandle.WaitOne(900);
                }
            }
        }
        finally
        {
            lock (gate)
            {
                if (Online && retainRecording && store != null) Mark(MeterKind.Disconnect);
                Online = false;
                pending = null; cancellation = null; Interlock = null;
            }
            if (!retainRecording) StopFile().GetAwaiter().GetResult();
        }
    }
}
