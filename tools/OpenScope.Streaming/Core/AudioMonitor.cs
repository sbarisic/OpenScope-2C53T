namespace OpenScope.Streaming;

// Pull from a dedicated source-rate ring. Disk and waveform consumers never
// resample. The 128-phase Blackman-windowed sinc rejects out-of-band audio
// before conversion to 48 kHz. Ring occupancy corrects slow clock drift.
public sealed class AudioMonitor
{
    public const int OutputRate = 48000;
    const int Phases = 128;
    readonly int Radius, Capacity;
    readonly int Target;
    readonly double rate, pole;
    readonly float[][] Kernel;
    readonly float[] ring;

    public AudioMonitor(double rate = Wire.Rate)
    {
        this.rate = rate;
        Radius = (int)Math.Ceiling(96 * rate / Wire.Rate);
        Capacity = (int)System.Numerics.BitOperations.RoundUpToPowerOf2((uint)Math.Ceiling(rate / 2));
        Target = (int)(rate * 0.115);
        pole = Math.Pow(0.9995, Wire.Rate / rate);
        ring = new float[Capacity];
        pos = Radius;
        Kernel = BuildKernel();
    }
    readonly object gate = new();
    long head;
    double pos, previous, dc;
    bool primed;
    public long Played { get; private set; }
    public long Underruns { get; private set; }
    public long Overruns { get; private set; }
    public int Buffered { get { lock (gate) return (int)(head - pos); } }

    float[][] BuildKernel()
    {
        double cut = 21000.0 / rate;
        var result = new float[Phases][];
        for (int p = 0; p < Phases; p++)
        {
            var k = result[p] = new float[Radius * 2];
            double sum = 0;
            for (int i = 0; i < k.Length; i++)
            {
                double x = i - Radius + 1 - (double)p / Phases;
                double a = Math.PI * x / Radius;
                double window = 0.42 + 0.5 * Math.Cos(a) + 0.08 * Math.Cos(2 * a);
                k[i] = (float)(window * (x == 0 ? 2 * cut : Math.Sin(2 * Math.PI * cut * x) / (Math.PI * x)));
                sum += k[i];
            }
            for (int i = 0; i < k.Length; i++) k[i] /= (float)sum;
        }
        return result;
    }

    public void Add(Block block)
    {
        lock (gate)
        {
            if (block.Gap != 0)
            {
                // After a starvation event the endpoint has already played
                // silence. Do not schedule the same outage a second time.
                if (primed && block.Gap < (ulong)Target)
                    for (int i = 0; i < (int)block.Gap; i++) ring[head++ & (Capacity - 1)] = 0;
                else
                {
                    head = 0;
                    pos = Radius;
                    primed = false;
                }
                previous = dc = 0;
            }
            foreach (var b in block.Samples)
            {
                double x = (b - 128) / 128.0;
                dc = x - previous + pole * dc;
                previous = x;
                ring[head++ & (Capacity - 1)] = (float)dc;
            }
            if (head - pos > Capacity - Radius)
            {
                pos = head - Target;
                Overruns++;
            }
        }
    }

    public void Read(Span<float> output, float gain)
    {
        lock (gate)
        {
            output.Clear();
            if (!primed && head - pos < Target) return;
            primed = true;
            double error = (head - pos - Target) / (double)Target;
            double step = rate / OutputRate * (1 + Math.Clamp(error * 0.004, -0.002, 0.002));
            for (int i = 0; i < output.Length; i++)
            {
                long n = (long)pos;
                if (n + Radius >= head)
                {
                    Underruns++;
                    primed = false;
                    break;
                }
                var k = Kernel[(int)((pos - n) * Phases)];
                int start = (int)(n - Radius + 1);
                float y = 0;
                for (int j = 0; j < k.Length; j++) y += k[j] * ring[(start + j) & (Capacity - 1)];
                output[i] = Math.Clamp(y * gain, -1, 1);
                Played++;
                pos += step;
            }
        }
    }
}
