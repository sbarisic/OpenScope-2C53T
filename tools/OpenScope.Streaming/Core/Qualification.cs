using System.Text.Json;

namespace OpenScope.Streaming;

[Flags]
public enum Workload { Disk = 1, Plot = 2, Audio = 4, Combined = 7 }

public sealed record Qualification(string Profile, uint Firmware, Workload Workload, byte Divisor)
{
    public static byte Choose(IEnumerable<Qualification> results, string profile, uint firmware, Workload wanted)
        => results.Where(q => q != null && q.Profile == profile && firmware != 0 && q.Firmware == firmware &&
            q.Divisor is >= 12 and <= 50 && wanted != 0 && (q.Workload & wanted) == wanted)
            .Select(q => q.Divisor).DefaultIfEmpty((byte)50).Min();

    // Read the file back after the writer has flushed. Detect leading and
    // trailing loss, incorrect offsets and silent sample corruption too.
    public static long Verify(string stem, uint session, byte divisor, byte source)
    {
        using var raw = File.OpenRead(stem + ".u8");
        ulong? next = null;
        bool end = false, header = false;
        byte[] buffer = new byte[Wire.Samples];
        foreach (var line in File.ReadLines(stem + ".jsonl"))
        {
            using var json = JsonDocument.Parse(line);
            var e = json.RootElement;
            if (end) throw new InvalidDataException("Unexpected index tail");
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
                    raw.ReadExactly(buffer);
                    if (source != 0 && !Wire.PatternMatches(new(first, buffer, 0, 0)))
                        throw new InvalidDataException("Recorded pattern mismatch");
                    next = first + Wire.Samples;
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
}
