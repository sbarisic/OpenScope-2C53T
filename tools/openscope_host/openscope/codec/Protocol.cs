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

    public const int Clock = 12500000;
    public const byte Stats = 0x35, Counters = 0xa4, Compact = 0xa5, Group = 0xa6;

    public static bool ValidData(ReadOnlySpan<byte> p, bool compact = false)
    {
        if (p.Length < (compact ? 26 : 29) || p.Length>540 ||
            Crc(p[..^4]) != ReadUInt32LittleEndian(p[^4..])) return false;
        if (compact && p[4] >> 4 == 15)
            return (ReadUInt16LittleEndian(p[4..]) & 0x108) == 8 && ReadDelta(p[12..^4],default);
        if (!compact || (p[4]&128)==0) return ValidBody(p,compact);
        Span<byte> expanded = stackalloc byte[528];
        int n = ExpandMask(p,expanded);
        return n>0 && ValidBody(expanded[..n],true);
    }

    // Only the stored bytes are protected by the wire CRC. Restore the
    // original mask and reserve four trailing bytes for the body parser.
    static int ExpandMask(ReadOnlySpan<byte> p, Span<byte> expanded)
    {
        int mode = (p[4] >> 4) & 7;
        if ((p[4]&8)==0 || mode==7) return 0;
        bool paired = mode is 1 or 2;
        int width = paired ? 128 : 64;
        var body = p[12..^4];
        int pos = width/8;
        if (body.Length <= pos || (body[0]&1)==0) return 0;
        p[..12].CopyTo(expanded);
        expanded[4] &= 127;
        byte blank = paired ? (byte)0 : (byte)255;
        for (int i=0;i<width;i++)
        {
            byte value = blank;
            if ((body[i/8] & (1 << (i%8))) != 0)
            {
                if (pos>=body.Length || body[pos]==blank) return 0;
                value=body[pos++];
            }
            expanded[12+i]=value;
        }
        int size = width+body.Length-pos;
        if (pos>=width || size>=Samples) return 0;
        body[pos..].CopyTo(expanded[(12+width)..]);
        return size+16;
    }

    static bool ValidBody(ReadOnlySpan<byte> p, bool compact)
    {
        if (compact)
        {
            // After mask expansion only bits 4..6 select prediction.
            if ((ReadUInt16LittleEndian(p[4..]) & 0x180) != 0) return false;
            int predictor = p[4] >> 4;
            if (predictor != 0 && (p[4] & 8) == 0) return false;
            if (predictor == 7) return ValidPeriod(p[12..^4]);
            if (predictor is 1 or 2)
            {
                if (p.Length is <145 or >=528 || (p[12] & 3) != 3) return false;
                int count = 128;
                foreach (byte codes in p.Slice(12,128))
                    count += System.Numerics.BitOperations.PopCount((uint)(codes & (codes >> 1) & 0x55));
                return count == p.Length - 16;
            }
        }
        else
        {
            int n = ReadUInt16LittleEndian(p[2..]);
            if (p[0] == 1) return n == p.Length - 28;
            if (p[0] != 2 || n != Samples || (p[1] & ~15) != 0) return false;
        }
        var body = p[(compact ? 12 : 24)..^4];
        if ((p[compact ? 4 : 1] & 8) == 0) return body.Length == Samples;
        if (body.Length is <65 or >=Samples || (body[0] & 1) != 0) return false;
        int literals = Samples;
        foreach (byte mask in body[..64]) literals -= System.Numerics.BitOperations.PopCount(mask);
        if (!compact || (p[4] & 0x40) == 0) return 64 + literals == body.Length;
        int prediction = p[4] >> 4;
        int bits = prediction == 4 ? 2 : prediction == 5 ? 4 : 1;
        int used = prediction == 6 ? literals - 1 : literals * bits;
        int length = 65 + (used + 7) / 8;
        if (body.Length != length || length >= (prediction == 6 ? 129 : 64 + literals)) return false;
        if (used % 8 != 0 && (body[^1] >> (used % 8)) != 0) return false;
        return true;
    }

    static bool ValidPeriod(ReadOnlySpan<byte> body)
    {
        if (body.Length is < 41 or >= Samples || body[0] is 0 or > 128) return false;
        int prefix = (body[0]+7)&~7, groups = (Samples-prefix)/8;
        int length = 1+prefix+(groups+1)/2;
        if (body.Length < length) return false;
        for (int i=0; i<(groups+1)/2; i++)
        {
            int pair = body[1+prefix+i], a = pair&15, b = pair>>4;
            if (a>8 || b>8 || (i*2+1 == groups && b != 0)) return false;
            length += a+b;
        }
        return length == body.Length;
    }

    static void DecodePeriod(ReadOnlySpan<byte> body, Span<byte> samples)
    {
        int lag = body[0], prefix = (lag+7)&~7, groups = (Samples-prefix)/8;
        body.Slice(1,prefix).CopyTo(samples);
        var widths = body[(prefix+1)..];
        var packed = widths[((groups+1)/2)..];
        int pos = prefix;
        for (int i=0; i<groups; i++)
        {
            int bits = (widths[i/2] >> ((i&1)*4)) & 15;
            ulong word = 0, mask = (1ul << bits)-1;
            if (packed.Length >= 8) word = ReadUInt64LittleEndian(packed);
            else for (int j=bits-1; j>=0; j--) word = (word<<8) | packed[j];
            packed = packed[bits..];
            for (int j=0; j<8; j++, pos++)
            {
                int zig = (int)(word & mask);
                word >>= bits;
                samples[pos] = unchecked((byte)(samples[pos-lag] + ((zig>>1) ^ -(zig&1))));
            }
        }
    }

    // Mode 15 retains the FPGA two-bit plane but replaces absolute
    // escapes with short steps or an absolute literal. An empty output
    // span checks the bitstream without allocating a sample buffer.
    static bool ReadDelta(ReadOnlySpan<byte> body, Span<byte> output)
    {
        if (body.Length is <130 or >=512 || (body[0]&3)!=3) return false;
        int pos=129, word=0, used=0, previous=body[128], raw=129;
        if (!output.IsEmpty) output[0]=(byte)previous;
        for (int i=1;i<Samples;i++)
        {
            int symbol=(body[i/4]>>(2*(i%4)))&3;
            if (symbol!=3) previous+=symbol==2 ? -1 : symbol;
            else
            {
                raw++;
                while (used<11 && pos<body.Length)
                {
                    word|=body[pos++]<<used;
                    used+=8;
                }
                int bits;
                if ((word&2)==0)
                {
                    previous+=(word&1)==0 ? 2 : -2;
                    bits=2;
                }
                else if ((word&1)==0)
                {
                    previous+=(word&4)==0 ? 3 : -3;
                    bits=3;
                }
                else if ((word&4)==0)
                {
                    previous+=(word&8)==0 ? 4 : -4;
                    bits=4;
                }
                else
                {
                    previous=(word>>3)&255;
                    bits=11;
                }
                if (bits>used) return false;
                used-=bits;
                word>>=bits;
            }
            if (!output.IsEmpty) output[i]=unchecked((byte)previous);
        }
        return raw<512 && body.Length<raw && pos==body.Length && used<8 && word==0;
    }

    // Only called on a validated frame. Predictors never span a lost block.
    public static byte[] Decode(ReadOnlySpan<byte> p, bool compact = false)
    {
        if (compact && p[4] >> 4 == 15)
        {
            byte[] decoded=new byte[Samples];
            if (!ReadDelta(p[12..^4],decoded)) throw new InvalidDataException("Invalid delta body");
            return decoded;
        }
        if (compact && (p[4]&128)!=0)
        {
            Span<byte> expanded = stackalloc byte[528];
            int n=ExpandMask(p,expanded);
            if (n==0) throw new InvalidDataException("Invalid sparse mask");
            return Decode(expanded[..n],true);
        }
        int header = compact ? 12 : 24;
        if ((!compact && p[0] == 1) || (p[compact ? 4 : 1] & 8) == 0) return p[header..^4].ToArray();
        byte[] samples = new byte[Samples];
        if (compact && p[4] >> 4 == 7)
        {
            DecodePeriod(p[header..^4],samples);
            return samples;
        }
        if (compact && (p[4] >> 4) == 3)
        {
            // One bit per sample, predicting an unchanged slope modulo 256.
            int cursor = header + 64, previous = 0, step = 0;
            for (int i = 0; i < Samples; i++)
            {
                byte sample = (p[header + i / 8] & (1 << (i % 8))) == 0
                    ? p[cursor++] : unchecked((byte)(previous + step));
                samples[i] = sample;
                step = i == 0 ? 0 : sample - previous;
                previous = sample;
            }
            return samples;
        }
        if (compact && (p[4] >> 4) is 1 or 2)
        {
            int cursor = header + 128;
            bool slope = (p[4] & 0x20) != 0;
            int previous = 0, step = 0;
            for (int i = 0; i < Samples; i++)
            {
                int symbol = (p[header + i/4] >> (2 * (i%4))) & 3;
                byte sample = symbol == 3 ? p[cursor++] :
                    unchecked((byte)(previous + step + (symbol == 2 ? -1 : symbol)));
                samples[i] = sample;
                step = slope && i != 0 ? sample - previous : 0;
                previous = sample;
            }
            return samples;
        }
        // A zero in the bitmap starts a run. Skip a whole word of
        // repeated codes at once. In mode 6 sample zero is absolute.
        int mode = compact ? p[4] >> 4 : 0;
        int bits = mode switch { 4 => 2, 5 => 4, 6 => 1, _ => 8 };
        int mask = (1 << bits) - 1;
        int pos = header + 64, bit = 0, start = 0;
        int basis = mode == 0 ? 0 : p[pos++];
        int value = basis;
        for (int i = 0; i < Samples; i+=64)
        {
            ulong changes = ~ReadUInt64LittleEndian(p[(header+i/8)..]);
            if (i==0 && mode==6) changes &= ~1UL;
            while (changes!=0)
            {
                int next = i + System.Numerics.BitOperations.TrailingZeroCount(changes);
                samples.AsSpan(start,next-start).Fill(unchecked((byte)value));
                start = next;
                int code = (p[pos+bit/8] >> (bit%8)) & mask;
                bit += bits;
                value = mode == 6 ? value + 1 - 2*code : basis + code;
                changes &= changes-1;
            }
        }
        samples.AsSpan(start).Fill(unchecked((byte)value));
        return samples;
    }

    static readonly uint[] Table = Enumerable.Range(0,256).Select(i =>
    {
        uint x = (uint)i;
        for (int j=0; j<8; j++) x = (x >> 1) ^ ((x & 1) * 0xedb88320u);
        return x;
    }).ToArray();

    public static uint Crc(ReadOnlySpan<byte> data)
    {
        uint crc = uint.MaxValue;
        foreach (byte value in data)
            crc = (crc >> 8) ^ Table[(byte)(crc ^ value)];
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

    public static byte[] Request(byte cmd, uint session, byte range = 0, byte ac = 0, byte source = 0, byte version = 1, byte divisor = 50, byte codecs = 1, bool grouped = false, byte groupFormats = 1)
    {
        if (cmd == Caps)
            return version == 2 && grouped && divisor is >=5 and <=11 ? Wrap(cmd,[2,4]) :
                version == 2 && divisor == 2 ? Wrap(cmd,[2,(byte)(grouped ? groupFormats switch {59=>7,27=>6,11=>5,_=>3} : 2)]) :
                version == 2 && (divisor < 12 || source >= 4)
                ? Wrap(cmd, [2, 1]) : Wrap(cmd, [version]);
        Span<byte> p = stackalloc byte[10];
        WriteUInt32LittleEndian(p, session);
        p[4] = range;
        p[5] = ac;
        p[6] = source;
        p[7] = divisor;
        p[8] = codecs;
        p[9] = groupFormats;
        return Wrap(cmd, p[..(cmd == Start ? (version == 2 ? (grouped ? 10 : 9) : 7) : 4)]);
    }

    public static bool PatternMatches(Block block, byte source = 1)
        => PatternMatches(block.First, block.Samples, source);

    internal static bool PatternMatches(ulong first, ReadOnlySpan<byte> values, byte source)
    {
        int tag = (int)(first / Samples & 255);
        if (values.Length > Samples) return false;
        ReadOnlySpan<byte> expected = source switch
        {
            4 => Patterns.Runs.AsSpan(tag * Samples, Samples),
            5 => Patterns.Triangle.AsSpan((tag & 7) * Samples, Samples),
            _ => Patterns.Ramp.AsSpan(tag * Samples, Samples)
        };
        return values.SequenceEqual(expected[..values.Length]);
    }

    // Only the low tag byte (three bits for the triangle) affects the
    // pattern. Use the same exact comparison live and during disk readback.
    static class Patterns
    {
        internal static readonly byte[] Ramp = Build(1);
        internal static readonly byte[] Runs = Build(4);
        internal static readonly byte[] Triangle = Build(5);

        static byte[] Build(byte source)
        {
            int tags = source == 5 ? 8 : 256;
            byte[] pattern = new byte[tags * Samples];
            for (int tag = 0; tag < tags; tag++)
                for (int i = 0; i < Samples; i++)
                    pattern[tag * Samples + i] = (byte)(source switch
                    {
                        5 => ((tag & 4) << 5) | (((i & 32) == 0 ? i & 31 : 31 - (i & 31)) << 2) | (tag & 3),
                        4 => (i >> 3) ^ tag,
                        _ => i ^ (i >> 8) ^ tag
                    });
            return pattern;
        }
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
        while (!input.IsEmpty)
        {
            if (used == 0)
            {
                int sync = input.IndexOf((byte)0xaa);
                if (sync < 0) return;
                input = input[sync..];
            }
            if (used < 4)
            {
                int take = Math.Min(4-used,input.Length);
                input[..take].CopyTo(buffer.AsSpan(used));
                used += take;
                input = input[take..];
            }
            // After a corrupt frame, the retained bytes may already
            // contain one or more complete replies. Drain those first.
            while (used >= 4)
            {
                byte cmd = buffer[1];
                int n = ReadUInt16BigEndian(buffer.AsSpan(2));
                bool valid = cmd switch
                {
                    Wire.Capabilities => n == 12 || n is >=19 and <=68,
                    Wire.State => n is 44 or 50 or 51,
                    Wire.Counters => n == 44,
                    Wire.Data => n is >= 29 and <= 540,
                    Wire.Group => n is >=26 and <=520,
                    Wire.Compact => n is >= 26 and <= 528,
                    0x82 => n == 1,
                    _ => false
                };
                if (valid && used < n + 5)
                {
                    int take = Math.Min(n+5-used,input.Length);
                    input[..take].CopyTo(buffer.AsSpan(used));
                    used += take;
                    input = input[take..];
                    if (used < n + 5) return;
                }
                if (valid)
                {
                    int i = 1;
                    ulong xor = 0;
                    for (; i+8 <= n+5; i+=8) xor ^= ReadUInt64LittleEndian(buffer.AsSpan(i));
                    for (; i < n+5; i++) xor ^= buffer[i];
                    xor ^= xor >> 32;
                    xor ^= xor >> 16;
                    xor = (byte)(xor ^ (xor >> 8));
                    var p = buffer.AsSpan(4, n);
                    valid = xor == 0 && (cmd != Wire.Group || BinaryGroups.Valid(p)) && (cmd is not (Wire.Data or Wire.Compact) ||
                        Wire.ValidData(p, cmd == Wire.Compact));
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

    // Like Accept, this receives only validated payloads from FrameReader.
    public Block[] AcceptGroup(ReadOnlySpan<byte> p, byte groupFormats = 3)
    {
        ulong first = ReadUInt64LittleEndian(p[4..]) & ~511UL;
        ulong length = (ulong)(1+(p[4]>>4))*Wire.Samples;
        if (ReadUInt32LittleEndian(p)!=session || first<Next || first>ulong.MaxValue-length)
        {
            Rejected++;
            return [];
        }
        var blocks = BinaryGroups.Decode(p,first,first-Next,groupFormats);
        Lost += first-Next;
        Next = first+length;
        return blocks;
    }

    public Block? Accept(ReadOnlySpan<byte> p, bool compact = false)
    {
        ulong first = compact ? ReadUInt64LittleEndian(p[4..]) & ~511UL : ReadUInt64LittleEndian(p[8..]);
        bool wrongSession = compact ? ReadUInt32LittleEndian(p) != session :
            ReadUInt32LittleEndian(p[4..]) != session || ReadUInt32LittleEndian(p[20..]) != session;
        if (wrongSession || (!compact && p[0] == 2 && first % Wire.Samples != 0) ||
            first < Next || first > ulong.MaxValue - Wire.Samples)
        {
            Rejected++;
            return null;
        }
        var block = new Block(first, Wire.Decode(p, compact), first - Next, p[compact ? 4 : 1]);
        Lost += block.Gap;
        Next = block.End;
        return block;
    }
}
