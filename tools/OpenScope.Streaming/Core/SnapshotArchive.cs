using System.Diagnostics;
using System.Text.Json;
using System.Threading.Channels;

namespace OpenScope.Streaming;

// One complete independent acquisition per line. All times are host
// arrival times. No samples are inferred between successive captures.
sealed class SnapshotArchive
{
    readonly Channel<(ScopeSnapshot Frame, long TimeUs, long Dropped, long Skipped)> queue =
        Channel.CreateBounded<(ScopeSnapshot, long, long, long)>(new BoundedChannelOptions(512)
        { SingleReader = true, SingleWriter = true });
    readonly long start = Stopwatch.GetTimestamp();
    readonly DateTimeOffset utc = DateTimeOffset.UtcNow;
    string reason = "Interrupted";
    long dropped, saved, skipped;
    uint previous;

    public Task Completion { get; }
    public string Name { get; }
    public int Backlog => queue.Reader.Count;
    public long Dropped => Interlocked.Read(ref dropped);
    public long Saved => Interlocked.Read(ref saved);
    public volatile string? Error;

    public SnapshotArchive(string path)
    {
        Name = Path.GetFileName(path);
        Completion = Task.Run(() => Write(path));
    }

    // Serialized by the reader. A slow disk must never block USB.
    public void Add(ScopeSnapshot frame)
    {
        long us = Stopwatch.GetElapsedTime(start).Ticks / 10;
        skipped += SnapshotReader.SkippedCommits(previous,frame.Id);
        previous = frame.Id;
        if (!queue.Writer.TryWrite((frame, us, Dropped, skipped))) Interlocked.Increment(ref dropped);
    }

    public void Finish(string why)
    {
        reason = why;
        queue.Writer.TryComplete();
    }

    static object ChannelData(ScopeSnapshot frame) => new
    {
        channel = frame.Channel + 1, range = frame.Range, flags = frame.Flags,
        headSkip = frame.HeadSkip, millivoltsPerCode = frame.MillivoltsPerCode,
        samples = frame.Samples
    };

    async Task Write(string path)
    {
        try
        {
            using var output = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.Read, 65536);
            void Line<T>(T value)
            {
                JsonSerializer.Serialize(output, value);
                output.WriteByte(10);
            }
            Line(new { type = "scope", version = 1, utc, continuous = false, format = "base64-u8" });
            await foreach (var (record, timeUs, lost, missed) in queue.Reader.ReadAllAsync())
            {
                // Keep both uncorrected 125 MS/s lanes for reproducible replay.
                var frame=record.RawLanes ?? record;
                Line(new
                {
                    pairedCh1 = record.RawLanes!=null,
                    type = "capture", id = frame.Id, arrivalUs = timeUs, queueDrops = lost, skippedCommits = missed,
                    rate = frame.Rate, timebase = frame.Timebase, ordered = frame.Ordered,
                    first = ChannelData(frame),
                    second = frame.Second is { } second ? ChannelData(second) : null
                });
                if ((Interlocked.Increment(ref saved) & 127) == 0) output.Flush();
            }
            Line(new { type = "end", records = Saved, queueDrops = Dropped, skippedCommits = skipped, reason });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException)
        {
            Error = ex.Message;
        }
    }
}
