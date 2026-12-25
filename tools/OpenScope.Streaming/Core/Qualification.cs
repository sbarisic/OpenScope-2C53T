using System.Text.Json;

namespace OpenScope.Streaming;

[Flags]
public enum Workload { Disk = 1, Plot = 2, Audio = 4, Combined = 7, Spectrum = 8 }

public sealed record Qualification(string Profile, uint Firmware, Workload Workload, byte Divisor)
{
    public static byte Choose(IEnumerable<Qualification> results, string profile, uint firmware, Workload wanted)
        => results.Where(q => q != null && q.Profile == profile && firmware != 0 && q.Firmware == firmware &&
            q.Divisor is >= 2 and <= 50 && wanted != 0 && (q.Workload & wanted) == wanted)
            .Select(q => q.Divisor).DefaultIfEmpty((byte)50).Min();

    // Read the file back after the writer has flushed. Detect leading and
    // trailing loss, incorrect offsets and silent sample corruption too.
    public static long Verify(string stem, uint session, byte divisor, byte source)
    {
        using var raw = new FileStream(stem + ".u8", FileMode.Open, FileAccess.Read,
            FileShare.Read, 65536, FileOptions.SequentialScan);
        using var index = new StreamReader(stem + ".jsonl", System.Text.Encoding.UTF8, true, 65536);
        ulong? next = null;
        bool end = false, header = false;
        byte[] buffer = new byte[Wire.Samples];
        void VerifyBlock(ulong first)
        {
            raw.ReadExactly(buffer);
            if (source != 0 && !Wire.PatternMatches(first, buffer, source))
                throw new InvalidDataException("Recorded pattern mismatch");
            next = checked(first + Wire.Samples);
        }

        foreach (var line in IndexLines(index))
        {
            if (end) throw new InvalidDataException("Unexpected index tail");
            if (next.HasValue && ExpectedData(line.Span, next.Value, raw.Position))
            {
                VerifyBlock(next.Value);
                continue;
            }
            using var json = JsonDocument.Parse(line.Span.ToString());
            var e = json.RootElement;
            switch (e.GetProperty("type").GetString())
            {
                case "session" when !header:
                    if (e.GetProperty("session").GetUInt32() != session ||
                        e.GetProperty("source").GetByte() != source ||
                        e.GetProperty("clockHz").GetInt32() != Wire.Clock ||
                        e.GetProperty("divisor").GetByte() != divisor ||
                        e.GetProperty("rate").GetDouble() != (double)Wire.Clock / divisor)
                        throw new InvalidDataException("Recording settings mismatch");
                    next = e.GetProperty("start").GetUInt64();
                    header = true;
                    break;
                case "data" when header:
                    ulong first = e.GetProperty("first").GetUInt64();
                    if (first != next || e.GetProperty("offset").GetInt64() != raw.Position ||
                        e.GetProperty("count").GetInt32() != Wire.Samples)
                        throw new InvalidDataException("Discontinuous recording");
                    VerifyBlock(first);
                    break;
                case "end" when header:
                    end = e.GetProperty("next").GetUInt64() == next &&
                          e.GetProperty("queueDrops").GetInt64() == 0 &&
                          e.GetProperty("reason").GetString() == "Stopped";
                    if (!end) throw new InvalidDataException("Incomplete recording");
                    break;
                default: throw new InvalidDataException("Recording has gaps or invalid entries");
            }
        }
        if (!end || raw.Position == 0 || raw.Position != raw.Length)
            throw new InvalidDataException("Incomplete recording");
        return raw.Length;
    }

    // Each row is valid until the next iteration. Only a row crossing
    // the buffer boundary needs a separate string.
    static IEnumerable<ReadOnlyMemory<char>> IndexLines(StreamReader index)
    {
        char[] chunk = new char[16384];
        int read;
        while ((read = index.ReadBlock(chunk)) > 0)
        {
            int start = 0;
            while (start < read)
            {
                int n = chunk.AsSpan(start, read - start).IndexOfAny('\r', '\n');
                if (n < 0)
                {
                    yield return string.Concat(chunk.AsSpan(start, read - start), index.ReadLine()).AsMemory();
                    break;
                }
                yield return chunk.AsMemory(start, n);
                start += n + 1;
                if (chunk[start - 1] != '\r') continue;
                if (start < read && chunk[start] == '\n') start++;
                else if (start == read && index.Peek() == '\n') index.Read();
            }
        }
    }

    // Compare the entire expected index row. Older or reformatted rows
    // still go through the general JSON validator above.
    static bool ExpectedData(ReadOnlySpan<char> line, ulong first, long offset)
    {
        if (line.Length is < 2 or > 128 || line[^1] != '}') return false;
        int colon = line.LastIndexOf(':');
        if (colon < 0 || !byte.TryParse(line[(colon+1)..^1], System.Globalization.NumberStyles.None,
            System.Globalization.CultureInfo.InvariantCulture, out byte flags)) return false;
        Span<char> expected = stackalloc char[128];
        int n = Recorder.FormatBlock(expected, first, offset, Wire.Samples, flags);
        return line.SequenceEqual(expected[..n]);
    }
}
