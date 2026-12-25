using System.Buffers.Binary;

namespace OpenScope.Streaming;

public enum Instrument : byte { Scope, Meter, Generator, Settings, Streaming }

public readonly record struct InstrumentState(Instrument Mode, byte Function, bool Pending, bool CanSelect = true)
{
    public static Instrument FromPage(int index) => index switch
    {
        0 => Instrument.Scope,
        1 or 4 => Instrument.Streaming,
        2 => Instrument.Meter,
        _ => throw new ArgumentOutOfRangeException(nameof(index))
    };

    public int Page => Mode switch { Instrument.Scope => 0, Instrument.Streaming => 1, Instrument.Meter => 2, _ => -1 };

    // Exchange only at request boundaries. Never inject a probe into a DATA stream
    // or between the two frames of a paired capture.
    internal static byte[] Exchange(Stream io, byte command, ReadOnlySpan<byte> payload, byte expected)
    {
        byte[] request = Wire.Wrap(command, payload);
        io.Write(request, 0, request.Length);
        int skipped = 0;
        while (io.ReadByte() != 0xaa)
            if (++skipped > 4096) throw new InvalidDataException("Missing instrument reply");
        Span<byte> header = stackalloc byte[3];
        io.ReadExactly(header);
        int length = BinaryPrimitives.ReadUInt16BigEndian(header[1..]);
        if (length > 256) throw new InvalidDataException("Oversized instrument reply");
        byte[] bytes = new byte[length];
        io.ReadExactly(bytes);
        int check = header[0] ^ header[1] ^ header[2];
        foreach (byte b in bytes) check ^= b;
        if (io.ReadByte() != check) throw new InvalidDataException("Bad instrument checksum");
        if (header[0] == 0x82) throw new NotSupportedException("Instrument request rejected");
        if (header[0] != expected) throw new InvalidDataException("Unexpected instrument reply");
        return bytes;
    }

    public static InstrumentState Read(Stream io, bool opening = true)
    {
        if (opening)
        {
            // CAPS is available in both FPGA configurations, including the idle stream.
            var caps = Exchange(io, Wire.Caps, [1], Wire.Capabilities);
            if (caps.Length != 12 || caps[0] != 1 || caps[1] > 6) throw new InvalidDataException("Invalid FPGA state");
            if (caps[1] is 4 or 5) throw new IOException("FPGA restarting");
            if (caps[1] == 6) throw new NotSupportedException("FPGA failed to start. Exit streaming on the handheld.");
            if (caps[1] != 0) return new(Instrument.Streaming, 255, false);
        }
        try
        {
            var reply = Exchange(io, 0x2e, [], 0x98);
            if (reply.Length != 3 || reply[0] > 3 || reply[2] > 1) throw new InvalidDataException("Invalid instrument state");
            return new((Instrument)reply[0], reply[1], reply[2] != 0);
        }
        catch (NotSupportedException)
        {
            // Earlier guest-stream builds still support device-to-PC tracking.
            var status = Exchange(io, 8, [], 0x85);
            if (status.Length < 17 || status[0] != 1 || status[1] > 3 || status.Length != 17 + status[16])
                throw new InvalidDataException("Invalid legacy status");
            return new((Instrument)status[1], 255, false, false);
        }
    }

    public void Request(Stream io, Instrument target)
    {
        if (target is not (Instrument.Scope or Instrument.Meter or Instrument.Streaming))
            throw new ArgumentOutOfRangeException(nameof(target));
        if (target == Mode) return;
        if (Pending) throw new InvalidOperationException("The instrument is already switching.");
        if (!CanSelect) throw new NotSupportedException("PC switching requires the instrument sync firmware.");
        if (Mode == Instrument.Streaming)
        {
            // The firmware routes this marker through the same exit as OK. It
            // deliberately gives no reply until the normal FPGA has booted.
            byte[] exit = Wire.Wrap(0x34, "FWC1"u8);
            io.Write(exit, 0, exit.Length);
            return;
        }
        var ack = Exchange(io, 0x2e, [(byte)Mode, Function, (byte)target], 0x98);
        if (ack.Length != 3 || ack[0] != (byte)Mode || ack[1] != Function || ack[2] != 1)
            throw new InvalidDataException("Unconfirmed instrument request");
    }
}

// One owner per connection. A worker yields before the next one opens the
// same serial number. Reconnects always observe the handheld first.
public sealed class FollowingMonitor(IMonitor transport, Instrument expected) : IMonitor
{
    public InstrumentState? Changed { get; private set; }
    public Stream Open() => transport.Open();
    public int SettleMs => transport.SettleMs;
    public IDisposable Listen(AudioMonitor monitor, Func<float> volume, Action<string> failed)
        => transport.Listen(monitor, volume, failed);
    public bool ModeChanged(Stream port, bool opening)
    {
        var state = InstrumentState.Read(port, opening);
        if (state.Mode == expected) return false;
        Changed = state;
        return true;
    }
}
