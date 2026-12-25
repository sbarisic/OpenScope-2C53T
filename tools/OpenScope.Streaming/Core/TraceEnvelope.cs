using System.Runtime.InteropServices;
using System.Runtime.Intrinsics;
using System.Runtime.Intrinsics.X86;

namespace OpenScope.Streaming;

public readonly record struct TraceSummary(int Count, long Total, int Min, int Max);

public static class TraceEnvelope
{
    // Place the newest complete rising edge one quarter into the view.
    // Bound analysis independently of the visible span. Never arm on the
    // far side of a gap, even if a trigger-looking step lands at its edge.
    public static int? RisingDelay(Block[] history, int span, byte? weakThreshold = null)
    {
        if (history.Length == 0 || span < 4) return null;
        ulong end = history[^1].End;
        int before = span / 4, after = span - before;
        int available = 0, lo = 255, hi = 0;
        Span<byte> window = stackalloc byte[8192];
        int n = 0;
        for (int j = history.Length - 1; j >= 0; j--)
        {
            var b = history[j];
            if (b.End != end - (ulong)available) break;
            int last = Math.Clamp(available + b.Samples.Length - after + 1, 0, b.Samples.Length);
            int take = Math.Min(last, window.Length - n);
            b.Samples.AsSpan(last-take, take).CopyTo(window.Slice(window.Length - n - take));
            available += b.Samples.Length;
            n += take;
            if (b.Gap != 0 || (n == window.Length && available >= span + n)) break;
        }
        if (n < 2 || available < span) return null;
        window = window[^n..];
        foreach (byte value in window)
        {
            lo = Math.Min(lo, value);
            hi = Math.Max(hi, value);
        }
        if (hi - lo < 4 || (hi - lo < 8 && !weakThreshold.HasValue)) return null;
        int threshold = hi - lo <= 9 && weakThreshold.HasValue ? weakThreshold.Value : (lo + hi + 1) / 2;
        int arm = threshold - Math.Max(2, (hi - lo) / 10);
        bool armed = false;
        int? delay = null;
        for (int i = 0; i < n; i++)
        {
            if (window[i] <= arm) armed = true;
            if (!armed || window[i] < threshold) continue;
            armed = false;
            if (n - 1 - i <= available - span) delay = n - 1 - i;
        }
        return delay;
    }

    // One division per pixel boundary instead of one per ADC sample.
    // Split a column if a gap lands inside it, even at the widest zoom.
    public static TraceSummary Draw(Block[] history, int span, int width,
                                    Action<int,int,int,bool> emit, int delay = 0)
    {
        if (history.Length == 0 || span <= 0 || width <= 0) return default;
        long finish = (long)history[^1].End - delay;
        long begin = finish - span;
        int x = -1, lo = 255, hi = 0, min = 255, max = 0, count = 0;
        long total = 0;
        bool first = true;
        // Long history is retained for the AC reference even at 10 us.
        // Seek to the first visible block without walking older samples.
        int left=0, right=history.Length;
        while (left<right)
        {
            int mid=left+(right-left)/2;
            if ((long)history[mid].End<=begin) left=mid+1;
            else right=mid;
        }
        foreach (var b in history.AsSpan(left))
        {
            if ((long)b.First >= finish) break;
            if (b.Gap != 0)
            {
                if (x >= 0) emit(x, lo, hi, first);
                x = -1;
                first = true;
            }
            long rel = (long)b.First - begin;
            int i = (int)Math.Max(0, -rel);
            int limit = (int)Math.Min(b.Samples.Length, span - rel);
            while (i < limit)
            {
                int col = (int)((rel + i) * width / span);
                if (col != x)
                {
                    if (x >= 0) { emit(x, lo, hi, first); first = false; }
                    x = col; lo = 255; hi = 0;
                }
                // ceil((col+1)*span/width) is the exclusive right edge.
                int end = (int)Math.Min(limit, ((col+1L)*span + width-1)/width - rel);
                if (Avx2.IsSupported && Sse41.IsSupported && end-i >= 64)
                {
                    ref byte start = ref MemoryMarshal.GetArrayDataReference(b.Samples);
                    var lower = Vector256.Create((byte)255);
                    var upper = Vector256<byte>.Zero;
                    Vector256<ulong> sum = default;
                    do
                    {
                        var chunk = Vector256.LoadUnsafe(ref start,(nuint)i);
                        lower = Avx2.Min(lower,chunk);
                        upper = Avx2.Max(upper,chunk);
                        sum += Avx2.SumAbsoluteDifferences(chunk,Vector256<byte>.Zero).AsUInt64();
                        i += 32;
                    } while (i <= end-32);
                    total += (long)Vector256.Sum(sum);
                    lo = Math.Min(lo,MinByte(lower));
                    hi = Math.Max(hi,255-MinByte(~upper));
                }
                for (; i < end; i++)
                {
                    int value = b.Samples[i];
                    lo = Math.Min(lo, value);
                    hi = Math.Max(hi, value);
                    total += value;
                }
                min = Math.Min(min, lo);
                max = Math.Max(max, hi);
            }
            count += limit - (int)Math.Max(0, -rel);
        }
        if (x >= 0) emit(x, lo, hi, first);
        return new(count, total, min, max);
    }

    static int MinByte(Vector256<byte> v)
    {
        var half = Sse2.Min(v.GetLower(), v.GetUpper());
        var bytes = Sse2.Min(half, Sse2.ShiftRightLogical128BitLane(half,8));
        return Sse41.MinHorizontal(Sse41.ConvertToVector128Int16(bytes).AsUInt16()).GetElement(0);
    }

    // Sum a block without losing precision when computing the AC reference.
    internal static int Sum(ReadOnlySpan<byte> values)
    {
        int i = 0, result = 0;
        if (Avx2.IsSupported && values.Length >= 32)
        {
            ref byte start = ref MemoryMarshal.GetReference(values);
            Vector256<ulong> sum = default;
            for (; i <= values.Length - 32; i += 32)
            {
                var chunk = Vector256.LoadUnsafe(ref start, (nuint)i);
                sum += Avx2.SumAbsoluteDifferences(chunk, Vector256<byte>.Zero).AsUInt64();
            }
            result = (int)Vector256.Sum(sum);
        }
        for (; i < values.Length; i++) result += values[i];
        return result;
    }
}
