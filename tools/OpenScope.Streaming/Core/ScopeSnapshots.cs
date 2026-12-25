using static System.Buffers.Binary.BinaryPrimitives;

namespace OpenScope.Streaming;

// GET_WAVEFORM returns independent instrument records. They have neither
// a continuous sample index nor a factory DC reference. Keep them out of
// the continuous timeline, raw recorder, qualification and audio paths.
public sealed record ScopeSnapshot(uint Id, int Channel, uint Rate, double MillivoltsPerCode,
                                   bool Provisional, byte[] Samples)
{
    public byte Timebase { get; init; }
    public byte Range { get; init; }
    public byte Flags { get; init; }
    public int HeadSkip { get; init; }
    public bool Ordered { get; init; }
    public ScopeSnapshot? Second { get; init; }
    public ScopeSnapshot? RawLanes { get; internal init; }

    // Match firmware/src/dsp/adc_rail.h. Only instrument records have
    // the -28 offset. Interpolation can mask a rail on the second lane
    // or create overshoot, so inspect the actual captured conversions.
    public bool AtRail => RawLanes is { } pair
        ? OnRail(pair.Samples) || (pair.Second!=null && OnRail(pair.Second.Samples))
        : OnRail(Samples);

    static bool OnRail(byte[] samples) =>
        samples.AsSpan().IndexOfAnyExceptInRange((byte)4,(byte)226)>=0;

    public static ScopeSnapshot Parse(ReadOnlySpan<byte> payload, int channel)
    {
        if (payload.Length < 24 || channel is < 0 or > 1 || payload[4]!=channel)
            throw new InvalidDataException("Unexpected scope response");
        int flags=payload[5], count=ReadUInt16LittleEndian(payload[8..]);
        int header=ReadUInt16LittleEndian(payload[10..]);
        int skip=ReadUInt16LittleEndian(payload[22..]);
        if (ReadUInt32LittleEndian(payload)==0 || count!=1024 || header<24 || header+count!=payload.Length || skip>=count || (flags&8)!=0)
            throw new InvalidDataException("Invalid scope record");
        uint hz = (flags&0x82)==2 ? ReadUInt32LittleEndian(payload[12..]) : 0;
        uint uv=ReadUInt32LittleEndian(payload[16..]);
        int codes=ReadUInt16LittleEndian(payload[20..]);
        double gain=(flags&0x24)!=0 && codes>0 ? uv/1000.0/codes : 0;
        return new(ReadUInt32LittleEndian(payload),channel,hz,gain,(flags&0x20)!=0,
                   payload[(header+skip)..].ToArray())
        {
            Timebase=payload[6], Range=payload[7], Flags=payload[5], HeadSkip=skip,
            Ordered=(flags&0x40)!=0
        };
    }
}

public sealed class SnapshotReader(IMonitor device, int channel)
{
    public volatile ScopeSnapshot? Latest;
    public volatile string Status="Connecting";
    public int Unique, Invalid;
    public long Skipped;
    // The MCU increments its generation once before and once after
    // publishing. Count missed commits, never estimated sample counts.
    internal static uint SkippedCommits(uint previous, uint current)
    {
        uint delta=unchecked(current-previous);
        return previous!=0 && (previous&1)==0 && (delta&1)==0 && delta is >2 and <0x80000000
            ? delta/2-1 : 0;
    }
    public long Updated;
    public volatile int RecordsPerSecond;

    // Read one reply with a fixed memory bound. Skip the startup banner.
    // Timeouts and malformed frames invalidate this connection, so a late
    // answer can never be appended to the next record.
    internal static ScopeSnapshot? ReadFrame(Stream port, int channel, byte[] buffer, bool lanes=false)
    {
        int start=0, used=0, end=4;
        while (used < end)
        {
            int n=port.Read(buffer,used,end-used);
            if (n==0) throw new EndOfStreamException();
            used+=n;
            if (used<4 || end!=4) continue;
            int sync=Array.IndexOf(buffer,(byte)0xaa,0,4);
            if (sync!=0)
            {
                if (sync<0) sync=4;
                start+=sync;
                if (start>4096) throw new InvalidDataException("Missing scope header");
                used-=sync;
                Array.Copy(buffer,sync,buffer,0,used);
                continue;
            }
            end=5+ReadUInt16BigEndian(buffer.AsSpan(2));
            if (end>buffer.Length || (buffer[1]!=(lanes ? 0x94 : 0x91) && !(buffer[1]==0x82 && end==6)))
                throw new InvalidDataException("Unexpected USB reply");
        }
        byte check=0;
        for (int i=1;i<end;i++) check^=buffer[i];
        if (check!=0) throw new InvalidDataException("Bad scope checksum");
        if (buffer[1]==0x82)
            return buffer[4] switch
            {
                1 or 9 when lanes => throw new IOException("CH1 250 MS/s needs updated firmware"),
                7 or 11 => null,
                12 => throw new IOException("Select Oscilloscope on the device"),
                _ => throw new IOException($"Scope rejected capture ({buffer[4]})")
            };
        return ScopeSnapshot.Parse(buffer.AsSpan(4,end-5),channel);
    }

    public const int Pair = 2;
    public const int FastCh1 = 3;

    static ScopeSnapshot? ReadCapture(Stream port, int selection, byte[] buffer)
    {
        if (selection<Pair) return ReadFrame(port,selection,buffer);
        // The MCU latches both channels on the same request. Publish only
        // the complete pair, even when one reply crosses a USB read.
        bool lanes=selection==FastCh1;
        var first=ReadFrame(port,0,buffer,lanes);
        if (first==null) return null;
        var second=ReadFrame(port,1,buffer,lanes);
        if (lanes && second!=null) return Ch1Lanes.Combine(first,second);
        if (second==null || first.Id!=second.Id || first.Rate!=second.Rate ||
            first.Timebase!=second.Timebase || first.Samples.Length!=second.Samples.Length ||
            !first.Ordered || !second.Ordered)
            throw new InvalidDataException("Channel records are not aligned");
        return first with { Second=second };
    }

    readonly object gate = new();
    SnapshotArchive? archive;
    Task closing = Task.CompletedTask;
    bool connected;
    volatile int generation;
    public int Connection => generation;
    public bool CanRecord { get { lock (gate) return connected && Latest!=null && archive==null && closing.IsCompleted; } }
    public int Backlog { get { lock(gate) return archive?.Backlog??0; } }
    public bool Recording { get { lock (gate) return archive!=null; } }
    public volatile string LastFile = "";
    public string FileStatus
    {
        get
        {
            lock (gate) return archive is { } a
                ? $"{a.Name} · {a.Saved:N0} written · {a.Dropped:N0} queue drops" : LastFile;
        }
    }

    public bool Record(string path, int connection)
    {
        lock (gate)
        {
            if (Connection!=connection || !CanRecord) return false;
            archive = new SnapshotArchive(path);
            return true;
        }
    }

    public Task CloseFile(string reason)
    {
        lock (gate)
        {
            if (archive is not { } a) return closing;
            archive=null;
            LastFile="Finishing recording…";
            a.Finish(reason);
            return closing=Report(a,reason);
        }
    }

    async Task Report(SnapshotArchive a, string reason)
    {
        await a.Completion.ConfigureAwait(false);
        LastFile = a.Error!=null ? $"Recording failed · {a.Error}"
            : $"{reason} · {a.Name} · {a.Saved:N0} written · {a.Dropped:N0} queue drops";
    }

    public void Run(CancellationToken cancel)
    {
        try { Receive(cancel); }
        finally
        {
            lock (gate) connected=false;
            CloseFile("Stopped").GetAwaiter().GetResult();
        }
    }

    void Receive(CancellationToken cancel)
    {
        if (channel is <0 or >FastCh1) throw new ArgumentOutOfRangeException(nameof(channel));
        byte[] request=channel==FastCh1 ? Wire.Wrap(0x2a,[]) : Wire.Wrap(0x22,[(byte)(channel==Pair ? 3 : 1<<channel)]);
        byte[] buffer=new byte[1100];
        while (!cancel.IsCancellationRequested)
        {
            try
            {
                using var port=device.Open();
                if (cancel.WaitHandle.WaitOne(device.SettleMs) || device.ModeChanged(port,true)) return;
                long nextProbe=Environment.TickCount64+350;
                lock (gate)
                {
                    generation++;
                    connected=true;
                }
                long started=Environment.TickCount64;
                int count=0, duplicates=0;
                uint previous=0;
                RecordsPerSecond=0;
                while (!cancel.IsCancellationRequested)
                {
                    if (Environment.TickCount64>=nextProbe)
                    {
                        if (device.ModeChanged(port,false)) return;
                        nextProbe=Environment.TickCount64+350;
                    }
                    port.Write(request,0,request.Length);
                    var frame=ReadCapture(port,channel,buffer);
                    long now=Environment.TickCount64;
                    if (frame==null)
                    {
                        Status=channel==FastCh1 ? "Waiting for CH1 alone at 125 MS/s per ADC" : "Waiting for capture";
                        Latest=null;
                    }
                    else
                    {
                        if (frame.Id!=previous)
                        {
                            Interlocked.Add(ref Skipped,SkippedCommits(previous,frame.Id));
                            previous=frame.Id;
                            Interlocked.Exchange(ref Updated,now);
                            Interlocked.Increment(ref Unique);
                            count++;
                            duplicates=0;
                            lock (gate)
                            {
                                Latest=frame;
                                archive?.Add(frame);
                            }
                        }
                        else if (duplicates<4) duplicates++;
                        if (Latest==null) Latest=frame;
                        Status="Scope snapshots";
                    }
                    lock (gate)
                        if (archive?.Error!=null) _=CloseFile("Failed");
                    if (now-started>=1000)
                    {
                        RecordsPerSecond=(int)Math.Round(1000.0*count/(now-started));
                        started=now;
                        count=0;
                    }
                    // One outstanding request. On fast timebases the USB exchange
                    // itself paces reads. Back off when stopped or waiting for a trigger.
                    int wait=frame==null ? 100 : duplicates>=4 ? 15 : 0;
                    if (wait!=0 && cancel.WaitHandle.WaitOne(wait)) return;
                }
            }
            catch (Exception ex) when (ex is IOException or TimeoutException or InvalidDataException
                                              or UnauthorizedAccessException or InvalidOperationException)
            {
                if (ex is InvalidDataException) Interlocked.Increment(ref Invalid);
                lock (gate)
                {
                    Latest=null;
                    connected=false;
                    _=CloseFile("Disconnected");
                }
                Status=ex is TimeoutException ? "Select Oscilloscope on the device" : ex.Message;
                if (cancel.WaitHandle.WaitOne(900)) return;
            }
        }
    }
}
