using System.Text.Json;
using System.Threading.Channels;

namespace OpenScope.Streaming;

public sealed class Recorder
{
    readonly Channel<Block> blocks = Channel.CreateBounded<Block>(new BoundedChannelOptions(2048)
    { SingleReader = true, SingleWriter = true });
    readonly Task writer;
    string reason = "interrupted";
    ulong? final;
    public string RawPath { get; }
    public long QueueDrops { get; private set; }
    public Task Completion => writer;

    public Recorder(string stem, uint session, int range, bool ac, int source, ulong? start = null, double? factoryZero = null)
    {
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
                rate = Wire.Rate,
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
                Line(new { type = "data", first = b.First, offset, count = b.Samples.Length, flags = b.Flags });
                expected = b.End;
                if (++batch == 128) { raw.Flush(); index.Flush(); batch = 0; }
            }
            raw.Flush();
            if (expected is ulong last && final is ulong end && end > last)
                Line(new { type = "gap", first = last, count = end - last });
            Line(new { type = "end", reason, next = final, queueDrops = QueueDrops });
        });
    }

    public void Add(Block b)
    {
        if (!blocks.Writer.TryWrite(b)) QueueDrops += b.Samples.Length;
    }

    public Task Finish(string why, ulong? position)
    {
        reason = why;
        final = position;
        blocks.Writer.TryComplete();
        return writer;
    }
}
