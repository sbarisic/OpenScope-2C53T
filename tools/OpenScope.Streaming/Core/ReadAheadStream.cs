namespace OpenScope.Streaming;

// Keep a read pending on Windows CDC while the parser verifies blocks,
// writes recordings or changes audio endpoints. One reader, one consumer.
// The underlying stream must have a finite read timeout.
public sealed class ReadAheadStream(Stream device) : Stream
{
    readonly byte[] ring = new byte[256 * 1024];
    readonly object gate = new();
    int tail, used;
    Thread? worker;
    bool closed, eof;
    Exception? failure;

    public override void Write(byte[] buffer, int offset, int count)
    {
        // The first write purges old input on SerialPort. Start reading
        // afterwards so DiscardInBuffer never aborts a pending read.
        device.Write(buffer, offset, count);
        Start();
    }

    void Start()
    {
        lock (gate)
        {
            ObjectDisposedException.ThrowIf(closed, this);
            if (worker != null) return;
            worker = new Thread(Pump) { IsBackground = true, Name = "CH1 serial receive" };
            worker.Start();
        }
    }

    void Pump()
    {
        try
        {
            while (true)
            {
                int head, room;
                lock (gate)
                {
                    while (used == ring.Length && !closed) Monitor.Wait(gate);
                    if (closed) return;
                    head = (tail + used) % ring.Length;
                    room = Math.Min(16384, Math.Min(ring.Length - used, ring.Length - head));
                }
                int n;
                try { n = device.Read(ring, head, room); }
                catch (TimeoutException) { continue; }
                lock (gate)
                {
                    used += n;
                    if (n == 0) eof = true;
                    Monitor.PulseAll(gate);
                    if (closed || eof) return;
                }
            }
        }
        catch (Exception ex)
        {
            lock (gate)
            {
                failure = ex;
                Monitor.PulseAll(gate);
            }
        }
    }

    public override int Read(byte[] buffer, int offset, int count)
    {
        var dest = buffer.AsSpan(offset, count);
        if (count == 0) return 0;
        Start();
        lock (gate)
        {
            while (used == 0 && !closed && !eof && failure == null)
                if (!Monitor.Wait(gate, 100)) throw new TimeoutException();
            ObjectDisposedException.ThrowIf(closed, this);
            if (used == 0 && failure != null) throw new IOException("CH1 serial read failed", failure);
            int n = Math.Min(used, count);
            int first = Math.Min(n, ring.Length - tail);
            ring.AsSpan(tail, first).CopyTo(dest);
            ring.AsSpan(0, n - first).CopyTo(dest[first..]);
            tail = (tail + n) % ring.Length;
            used -= n;
            Monitor.PulseAll(gate);
            return n;
        }
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            lock (gate)
            {
                if (closed) return;
                closed = true;
                Monitor.PulseAll(gate);
            }
            // Normal serial reads time out in 100 ms. Closing the port
            // also interrupts an outstanding read on unplug.
            worker?.Join(250);
            device.Dispose();
        }
        base.Dispose(disposing);
    }

    public override bool CanRead => device.CanRead;
    public override bool CanWrite => device.CanWrite;
    public override bool CanSeek => false;
    public override long Length => throw new NotSupportedException();
    public override long Position { get => throw new NotSupportedException(); set => throw new NotSupportedException(); }
    public override void Flush() => device.Flush();
    public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
    public override void SetLength(long value) => throw new NotSupportedException();
}
