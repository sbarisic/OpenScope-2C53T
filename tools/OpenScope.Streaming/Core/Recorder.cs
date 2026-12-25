using System.Globalization;
using System.Text.Json;
using System.Threading.Channels;

namespace OpenScope.Streaming;

public sealed class Recorder
{
    readonly Channel<Block> blocks;
    public int Backlog => blocks.Reader.Count;
    public int PeakBacklog { get; private set; }
    readonly Task writer;
    string reason = "interrupted";
    ulong? final;
    public string RawPath { get; }
    public long QueueDrops { get; private set; }
    public Task Completion => writer;

    public Recorder(string stem, uint session, int range, bool ac, int source, ulong? start = null, double? factoryZero = null, byte divisor = 50, byte protocol = 1, string? profile = null)
    {
        // Preserve the original queue at 250 kS/s and budget at least
        // two seconds of decoded samples even at the highest native rate.
        int capacity = Math.Max(2048, (int)Math.Ceiling(2.0 * Wire.Clock / divisor / Wire.Samples));
        blocks = Channel.CreateBounded<Block>(new BoundedChannelOptions(capacity)
        { SingleReader = true, SingleWriter = true });
        RawPath = stem + ".u8";
        var utc = DateTimeOffset.UtcNow;
        writer = Task.Run(async () =>
        {
            using var raw = new FileStream(RawPath, FileMode.CreateNew, FileAccess.Write, FileShare.Read, 65536);
            using var index = new StreamWriter(new FileStream(stem + ".jsonl", FileMode.CreateNew, FileAccess.Write, FileShare.Read));
            void Line(object v) => index.WriteLine(JsonSerializer.Serialize(v));
            Line(new
            {
                type = "session",
                session,
                utc,
                start,
                rate = (double)Wire.Clock / divisor, clockHz = Wire.Clock, divisor, protocol, profile,
                range,
                ac,
                source,
                factoryZero,
                format = "unsigned-8"
            });
            ulong? expected = start;
            int batch = 0;
            await foreach (var b in blocks.Reader.ReadAllAsync())
            {
                if (expected is ulong from && b.First > from)
                    Line(new { type = "gap", first = from, count = b.First - from });
                long offset = raw.Position;
                raw.Write(b.Samples);
                WriteBlock(index,b,offset);
                expected = b.End;
                if (++batch == 128) { raw.Flush(); index.Flush(); batch = 0; }
            }
            raw.Flush();
            if (expected is ulong last && final is ulong end && end > last)
                Line(new { type = "gap", first = last, count = end - last });
            Line(new { type = "end", reason, next = final, queueDrops = QueueDrops });
        });
    }

    // At 6.25 MS/s the index contains over 12,000 entries per second.
    // These fields are all integers. Format in place with invariant digits,
    // keeping the exact JSON Lines layout and the same flush boundaries.
    static void WriteBlock(StreamWriter index, Block block, long offset)
    {
        Span<char> line=stackalloc char[128];
        int n = FormatBlock(line, block.First, offset, block.Samples.Length, block.Flags);
        index.WriteLine(line[..n]);
    }

    internal static int FormatBlock(Span<char> line, ulong first, long offset, int count, byte flags)
    {
        if (!line.TryWrite(CultureInfo.InvariantCulture,
            $$$"""{"type":"data","first":{{{first}}},"offset":{{{offset}}},"count":{{{count}}},"flags":{{{flags}}}}""",
            out int n))
            throw new InvalidDataException("Index entry exceeded the fixed buffer");
        return n;
    }

    public void Add(Block b)
    {
        if (!blocks.Writer.TryWrite(b)) QueueDrops += b.Samples.Length;
        PeakBacklog = Math.Max(PeakBacklog,blocks.Reader.Count);
    }

    public Task Finish(string why, ulong? position)
    {
        reason = why;
        final = position;
        blocks.Writer.TryComplete();
        return writer;
    }
}
