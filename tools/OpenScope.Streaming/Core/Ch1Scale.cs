namespace OpenScope.Streaming;

// Same order and BNC-referred gain as firmware/src/ui/scope_cal.c.
// This is a shared slope calibration. The hardware offset varies by unit,
// range and reference setting. STATE can supply the DC zero separately.
public readonly record struct Ch1Scale(int Range, double Zero)
{
    static readonly double[] MillivoltsPerCode =
        [0.4028, 0.7981, 1.9872, 3.927, 7.82, 19.92, 39.63, 78.55, 193.5, 384.2];

    public static int Count => MillivoltsPerCode.Length;
    public double? ReportedGain { get; init; }
    public double Millivolts(double code) => Span(code-Zero);
    public double Span(double codes) => codes * (ReportedGain ?? MillivoltsPerCode[Range]);

    public static string RangeLabel(int range)
    {
        double mv = MillivoltsPerCode[range] * 32;
        var amount = mv < 1000 ? $"{Math.Round(mv, MidpointRounding.AwayFromZero):0} mV" : $"{mv / 1000:0.00} V";
        return (range >= 8 ? "≈" : "") + amount + "/div";
    }

    public static string Format(double mv)
    {
        if (Math.Abs(mv) < 0.005) return "0 V";
        return Math.Abs(mv) switch
        {
            < 100 => $"{mv:0.##} mV",
            < 1000 => $"{mv:0.#} mV",
            < 10000 => $"{mv / 1000:0.###} V",
            _ => $"{mv / 1000:0.##} V"
        };
    }

    // Eight divisions of 32 codes. Leave half a code at each rail.
    public static double HeightFraction(double code) => (255.5 - code) / 256;

    // Use up to 250 ms, independently of display zoom. Never include a
    // previous run of samples across a gap in a newly established zero.
    public static double? RecentMean(Block[] history, int minimum = 1, int rate = Wire.Rate)
    {
        int n = 0, sum = 0;
        for (int i = history.Length - 1; i >= 0; i--)
        {
            var block = history[i];
            int take = Math.Min(block.Samples.Length, rate / 4 - n);
            sum += TraceEnvelope.Sum(block.Samples.AsSpan(block.Samples.Length - take));
            n += take;
            if (n == rate / 4 || block.Gap != 0) break;
        }
        return n < minimum ? null : (double)sum / n;
    }
}
