using static System.Buffers.Binary.BinaryPrimitives;

namespace OpenScope.Streaming;

public sealed record Block(ulong First, byte[] Samples, ulong Gap, byte Flags)
{
    public ulong End => First + (ulong)Samples.Length;
}

public static class Wire
{
    public const int Rate = 250000, Samples = 512;
    public const byte Caps = 0x30, Start = 0x31, Stop = 0x32, Status = 0x33;
    public const byte Capabilities = 0xa0, State = 0xa1, Data = 0xa2;

    public static uint Crc(ReadOnlySpan<byte> data)
    {
        uint crc = uint.MaxValue;
        foreach (byte value in data)
        {
            crc ^= value;
            for (int i = 0; i < 8; i++)
                crc = (crc >> 1) ^ ((crc & 1) == 1 ? 0xedb88320u : 0);
        }
        return ~crc;
    }

    public static byte[] Wrap(byte command, ReadOnlySpan<byte> payload)
    {
        byte[] frame = new byte[payload.Length + 5];
        frame[0] = 0xaa;
        frame[1] = command;
        WriteUInt16BigEndian(frame.AsSpan(2), checked((ushort)payload.Length));
        payload.CopyTo(frame.AsSpan(4));
        for (int i = 1; i < frame.Length - 1; i++) frame[^1] ^= frame[i];
        return frame;
    }

    public static byte[] Request(byte cmd, uint session, byte range = 0, byte ac = 0, byte source = 0)
    {
        if (cmd == Caps) return Wrap(cmd, [1]);
        Span<byte> p = stackalloc byte[7];
        WriteUInt32LittleEndian(p, session);
        p[4] = range;
        p[5] = ac;
        p[6] = source;
        return Wrap(cmd, p[..(cmd == Start ? 7 : 4)]);
    }

    public static bool PatternMatches(Block block)
    {
        for (int i = 0; i < block.Samples.Length; i++)
            if (block.Samples[i] != (byte)(i ^ (int)(block.First / Samples) ^ (i >> 8))) return false;
        return true;
    }
}

// One parser per connection. Never interpret a length from random console
// text as an unbounded allocation. On failure retain any nested sync byte.
public sealed class FrameReader
{
    readonly byte[] buffer = new byte[545];
    int used;
    public long BadFrames { get; private set; }

    public void Feed(ReadOnlySpan<byte> input, Action<byte, byte[]> receive)
    {
        foreach (byte value in input)
        {
            if (used == 0 && value != 0xaa) continue;
            buffer[used++] = value;
            while (used >= 4)
            {
                byte cmd = buffer[1];
                int n = ReadUInt16BigEndian(buffer.AsSpan(2));
                bool valid = cmd switch
                {
                    Wire.Capabilities => n == 12,
                    Wire.State => n == 44,
                    Wire.Data => n is >= 29 and <= 540,
                    0x82 => n == 1,
                    _ => false
                };
                if (valid && used < n + 5) break;
                if (valid)
                {
                    byte xor = 0;
                    for (int i = 1; i < n + 5; i++) xor ^= buffer[i];
                    var p = buffer.AsSpan(4, n);
                    valid = xor == 0 && (cmd != Wire.Data ||
                        (p[0] == 1 && ReadUInt16LittleEndian(p[2..]) == n - 28 &&
                         Wire.Crc(p[..^4]) == ReadUInt32LittleEndian(p[^4..])));
                    if (valid) receive(cmd, p.ToArray());
                }
                if (!valid) BadFrames++;
                int start = Array.IndexOf(buffer, (byte)0xaa, valid ? n + 5 : 1,
                    used - (valid ? n + 5 : 1));
                if (start < 0) used = 0;
                else
                {
                    used -= start;
                    Buffer.BlockCopy(buffer, start, buffer, 0, used);
                }
            }
        }
    }
}

public sealed class Timeline(uint session)
{
    public ulong Next { get; private set; }
    public ulong Lost { get; private set; }
    public long Rejected { get; private set; }

    public Block? Accept(ReadOnlySpan<byte> p)
    {
        ulong first = ReadUInt64LittleEndian(p[8..]);
        if (ReadUInt32LittleEndian(p[4..]) != session || ReadUInt32LittleEndian(p[20..]) != session ||
            first < Next || first > ulong.MaxValue - Wire.Samples)
        {
            Rejected++;
            return null;
        }
        var block = new Block(first, p[24..^4].ToArray(), first - Next, p[1]);
        Lost += block.Gap;
        Next = block.End;
        return block;
    }
}
