using System.Text.Json;

namespace OpenScope.Streaming;

// Index independent scope records by offset. Contiguous CH1 data rows collapse
// into extents, so a long gap-free stream needs just one seek entry.
public sealed class RecordingReview
{
    readonly record struct Extent(long Start, long End, long Offset);
    readonly List<Extent> extents = [];
    readonly List<(long offset, long arrival)> captures = [];
    public long ArrivalUs(int index) => captures[index].arrival;
    readonly string index, raw;
    public bool Scope { get; }
    public bool Complete { get; private set; }
    public string Warning { get; private set; } = "Incomplete recording · verified portion only";
    public int Count => captures.Count;
    public long Length { get; private set; }
    public double Rate { get; }
    public double Gain { get; }
    public double? Zero { get; }
    public long First { get; }
    public int Gaps { get; private set; }

    public RecordingReview(string file, CancellationToken cancel = default, Action? throttle = null)
    {
        index = Path.ChangeExtension(file, "jsonl");
        raw = Path.ChangeExtension(file, "u8");
        using var input = File.OpenRead(index);
        var buffer = new byte[65536];
        int used = 0, read = 0;
        long pos = 0, offset = 0;
        // Never allow an untrusted JSONL line to grow an unbounded allocation.
        var line = new byte[32768];
        int Next()
        {
            int length = 0;
            while (true)
            {
                if (used == read)
                {
                    cancel.ThrowIfCancellationRequested();
                    used = 0; read = input.Read(buffer);
                    if (read == 0) return length;
                }
                int end = Array.IndexOf(buffer, (byte)10, used, read - used);
                int n = (end < 0 ? read : end) - used;
                if (length + n > line.Length) throw new InvalidDataException("Index row exceeds size limit");
                Buffer.BlockCopy(buffer, used, line, length, n);
                used += n; length += n; pos += n;
                if (end >= 0) { ++pos; ++used; return length; }
            }
        }
        using var header = JsonDocument.Parse(line.AsMemory(0, Next()));
        var h = header.RootElement;
        string? kind = h.GetProperty("type").GetString();
        Scope = kind == "scope";
        long bytes = 0;
        if (Scope)
        {
            if (h.GetProperty("version").GetInt32() != 1 || h.GetProperty("format").GetString() != "base64-u8")
                throw new InvalidDataException("Unsupported scope file");
        }
        else
        {
            if (kind != "session" || h.GetProperty("format").GetString() != "unsigned-8" ||
               (h.TryGetProperty("protocol", out var protocol) && protocol.GetInt32() is not (1 or 2)))
                throw new InvalidDataException("Select a scope or CH1 recording");
            bytes = new FileInfo(raw).Length;
            First = h.TryGetProperty("start", out var start) && start.ValueKind == JsonValueKind.Number ? start.GetInt64() : -1;
            Rate = h.TryGetProperty("clockHz", out var clock) && h.TryGetProperty("divisor", out var div) ?
                clock.GetDouble() / div.GetDouble() : h.GetProperty("rate").GetDouble();
            if (!(Rate >= 48000 && Rate <= 8000000)) throw new InvalidDataException("Invalid sample rate");
            if (h.GetProperty("source").GetInt32() == 0)
            {
                int range = h.GetProperty("range").GetInt32();
                if ((uint)range >= Ch1Scale.Count) throw new InvalidDataException("Invalid range");
                Gain = new Ch1Scale(range, 0).Span(1);
                if (!h.GetProperty("ac").GetBoolean() && h.TryGetProperty("factoryZero", out var zero) &&
                   zero.ValueKind == JsonValueKind.Number && zero.GetDouble() is > 0 and < 255) Zero = zero.GetDouble();
            }
        }
        int rows = 0;
        try
        {
            while (true)
            {
                if ((rows++ & 4095) == 0) { cancel.ThrowIfCancellationRequested(); throttle?.Invoke(); }
                long here = pos;
                int size = Next();
                if (size == 0) break;
                using var doc = JsonDocument.Parse(line.AsMemory(0, size));
                var row = doc.RootElement;
                var type = row.GetProperty("type").GetString();
                if (type == "end")
                {
                    if (Scope ? row.GetProperty("records").GetInt64() != Count :
                       bytes != offset || (row.TryGetProperty("next", out var end) && end.ValueKind == JsonValueKind.Number &&
                       end.GetInt64() != First + Length)) break;
                    if (pos != input.Length) break;
                    Complete = true;
                    Warning = "";
                    break;
                }
                if (Scope)
                {
                    if (type != "capture") break;
                    ParseCapture(row);
                    captures.Add((here, row.GetProperty("arrivalUs").GetInt64()));
                    continue;
                }
                long first = row.GetProperty("first").GetInt64(), n = row.GetProperty("count").GetInt64();
                if (First < 0) First = first;
                if (first < 0 || first != checked(First + Length) || n <= 0 || n > long.MaxValue - first) break;
                if (type == "gap") ++Gaps;
                else if (type == "data")
                {
                    if (row.GetProperty("offset").GetInt64() != offset || n > bytes - offset) break;
                    if (extents.Count > 0 && extents[^1].End == Length)
                        extents[^1] = extents[^1] with { End = Length + n };
                    else extents.Add(new(Length, Length + n, offset));
                    offset += n;
                }
                else break;
                Length += n;
            }
        }
        catch (Exception e) when (e is JsonException or InvalidDataException or FormatException or
            InvalidOperationException or OverflowException or KeyNotFoundException)
        {
            Warning = "Damaged index · verified portion only";
        }
        if (Scope ? Count == 0 : offset == 0) throw new InvalidDataException("Recording has no verified samples.");
    }

    static ScopeSnapshot ParseCapture(JsonElement row)
    {
        ScopeSnapshot Parse(JsonElement e)
        {
            var bytes = e.GetProperty("samples").GetBytesFromBase64();
            byte flags = e.GetProperty("flags").GetByte();
            int ch = e.GetProperty("channel").GetInt32() - 1;
            double gain = e.GetProperty("millivoltsPerCode").GetDouble();
            int skip = e.GetProperty("headSkip").GetInt32();
            if (skip is < 0 or >= 1024 || bytes.Length != 1024 - skip || ch is < 0 or > 1 || gain < 0 || !double.IsFinite(gain))
                throw new InvalidDataException("Invalid saved channel");
            return new(row.GetProperty("id").GetUInt32(), ch, row.GetProperty("rate").GetUInt32(), gain, (flags & 32) != 0, bytes)
            {
                Timebase = row.GetProperty("timebase").GetByte(),
                Range = e.GetProperty("range").GetByte(),
                Flags = flags,
                HeadSkip = skip,
                Ordered = row.GetProperty("ordered").GetBoolean()
            };
        }
        var a = Parse(row.GetProperty("first"));
        var b = row.TryGetProperty("second", out var second) && second.ValueKind == JsonValueKind.Object ? Parse(second) : null;
        if (row.TryGetProperty("pairedCh1", out var paired) && paired.GetBoolean())
            return Ch1Lanes.Combine(a, b ?? throw new InvalidDataException("Missing ADC lane"));
        if (b != null && (a.Channel == b.Channel || a.Samples.Length != b.Samples.Length))
            throw new InvalidDataException("Invalid channel pair");
        return a with { Second = b };
    }
    public ScopeSnapshot Capture(int i)
    {
        using var f = File.OpenRead(index);
        f.Position = captures[i].offset;
        var bytes = new byte[Math.Min(32768, f.Length - f.Position)];
        f.ReadExactly(bytes);
        int n = Array.IndexOf(bytes, (byte)10);
        using var doc = JsonDocument.Parse(bytes.AsMemory(0, n < 0 ? bytes.Length : n));
        return ParseCapture(doc.RootElement);
    }
    public IEnumerable<Block> Window(long from, int length)
    {
        if (from < 0 || length < 0 || length > 8_000_000) throw new ArgumentOutOfRangeException();
        using var file = File.OpenRead(raw);
        long prev = from, end = checked(from + length);
        int lo = 0, hi = extents.Count;
        while (lo < hi)
        {
            int mid = lo + (hi - lo) / 2;
            if (extents[mid].End <= from) lo = mid + 1; else hi = mid;
        }
        for (int i = lo; i < extents.Count && extents[i].Start < end; i++)
        {
            var e = extents[i];
            long left = Math.Max(from, e.Start), right = Math.Min(end, e.End);
            file.Position = e.Offset + left - e.Start;
            var bytes = new byte[checked((int)(right - left))];
            file.ReadExactly(bytes);
            yield return new((ulong)left, bytes, (ulong)(left - prev), 0);
            prev = right;
        }
    }

    // Audio is read in bounded intervals. Silence occupies missing time,
    // whereas the sample file itself contains only bytes that arrived.
    public IEnumerable<float[]> Playback(long start, CancellationToken token)
    {
        const int output = AudioMonitor.OutputRate;
        if (Scope || start < 0 || start > Length) throw new ArgumentOutOfRangeException(nameof(start));
        long frames = 0, loaded = -1;
        var filter = new AudioMonitor(Rate);
        using var file = File.OpenRead(raw);
        int i = 0;
        while (i < extents.Count && extents[i].End <= start) i++;
        for (long at = start; at < Length;)
        {
            token.ThrowIfCancellationRequested();
            int size = (int)Math.Min(Length - at, Rate / 32);
            var samples = new float[Math.Max(0, (int)(Math.Round((at + size - start) * output / Rate) - frames))];
            while (i < extents.Count && extents[i].Start < at + size)
            {
                token.ThrowIfCancellationRequested();
                var span = extents[i];
                long left = Math.Max(at, span.Start), right = Math.Min(at + size, span.End);
                if (loaded < left)
                {
                    filter.SeekOffline();
                    file.Position = span.Offset + left - span.Start;
                    loaded = left;
                }
                long ahead = right + Math.Min(span.End - right, filter.LookAhead);
                if (ahead > loaded)
                {
                    var bytes = new byte[checked((int)(ahead - loaded))];
                    file.ReadExactly(bytes);
                    filter.Add(new((ulong)loaded, bytes, 0, 0));
                    loaded = ahead;
                }
                if (loaded == span.End) filter.PadOffline();
                int a = (int)(Math.Round((left - start) * output / Rate) - frames);
                int z = (int)(Math.Round((right - start) * output / Rate) - frames);
                filter.Read(samples.AsSpan(a, z - a), .55f, true);
                if (right < span.End) break;
                i++;
            }
            at += size;
            frames += samples.Length;
            yield return samples;
        }
    }
}
