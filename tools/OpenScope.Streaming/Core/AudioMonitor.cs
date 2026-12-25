using System.Numerics;
using System.Runtime.CompilerServices;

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

    RadioReceiver? radio;
    readonly double inputRate;
    readonly float[]? quadrature;

    public AudioMonitor(double rate = Wire.Rate, RadioTuning tuning = default)
    {
        inputRate=rate;
        if (tuning.Mode!=AudioMode.Direct)
        {
            radio=new RadioReceiver(tuning,rate);
            rate=radio.Rate;
        }
        this.rate = rate;
        Radius = (int)Math.Ceiling(96 * rate / Wire.Rate);
        Capacity = (int)System.Numerics.BitOperations.RoundUpToPowerOf2((uint)Math.Ceiling(rate / 2));
        Target = (int)(rate * 0.115);
        pole = Math.Pow(0.9995, Wire.Rate / rate);
        ring = new float[Capacity];
        if (radio!=null) quadrature=new float[Capacity];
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

    // The sample clock, CIC divisor and sinc kernel stay the same.
    // Drop old I/Q history before the new oscillator reaches playback.
    internal void Retune(RadioTuning tuning)
    {
        lock (gate)
        {
            if (radio==null || tuning.Mode==AudioMode.Direct)
                throw new InvalidOperationException("Retuning requires a radio receiver");
            radio=new RadioReceiver(tuning,inputRate);
            head=0;
            pos=Radius;
            primed=false;
        }
    }

    float[][] BuildKernel()
    {
        double cut = (radio==null ? 21000.0 : 8000.0) / rate;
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

    [MethodImpl(MethodImplOptions.AggressiveOptimization)]
    public void Add(Block block)
    {
        lock (gate)
        {
            if (radio!=null)
            {
                if (block.Gap!=0)
                {
                    head=0;
                    pos=Radius;
                    primed=false;
                    radio.Reset();
                }
                radio.Add(block.Samples,ring,quadrature!,ref head);
            }
            else AddDirect(block);
            if (head - pos > Capacity - Radius)
            {
                pos = head - Target;
                radio?.ResetDetector();
                Overruns++;
            }
        }
    }

    void AddDirect(Block block)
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
    }

    // Keep the full sinc kernel at high rates. Split at the circular
    // wrap once per output sample so each dot product is contiguous.
    [MethodImpl(MethodImplOptions.AggressiveOptimization)]
    static float Dot(ReadOnlySpan<float> k, ReadOnlySpan<float> samples)
    {
        int i=0;
        float sum=0;
        if (Vector.IsHardwareAccelerated)
        {
            int w=Vector<float>.Count;
            Vector<float> a=default, b=default;
            for (;i<=k.Length-2*w;i+=2*w)
            {
                a += new Vector<float>(k.Slice(i,w)) * new Vector<float>(samples.Slice(i,w));
                b += new Vector<float>(k.Slice(i+w,w)) * new Vector<float>(samples.Slice(i+w,w));
            }
            sum=Vector.Sum(a+b);
        }
        for (;i<k.Length;i++) sum+=k[i]*samples[i];
        return sum;
    }

    // A saved stream has an exact sample clock. Reuse kernels across gaps,
    // start at the requested sample, and supply zero context on both edges.
    internal int LookAhead => Radius+(int)Math.Ceiling(rate/OutputRate)+2;
    internal void SeekOffline()
    {
        head=0;
        pos=previous=dc=0;
        Array.Clear(ring, Capacity-Radius, Radius);
    }
    internal void PadOffline()
    {
        for(int i=0;i<LookAhead;i++) ring[head++ & (Capacity-1)]=0;
    }

    public void Read(Span<float> output, float gain, bool offline=false)
    {
        lock (gate)
        {
            output.Clear();
            if (!offline && !primed && head - pos < Target) return;
            primed = true;
            double error = offline ? 0 : (head - pos - Target) / (double)Target;
            double step = rate / OutputRate * (1 + Math.Clamp(error * 0.004, -0.002, 0.002));
            for (int i = 0; i < output.Length; i++)
            {
                long n = (long)pos;
                if (n + Radius >= head)
                {
                    Underruns++;
                    radio?.ResetDetector();
                    primed = false;
                    break;
                }
                var k = Kernel[(int)((pos - n) * Phases)];
                int start = (int)((n - Radius + 1) & (Capacity - 1));
                int first = Math.Min(Capacity - start, k.Length);
                float y = Dot(k.AsSpan(0,first),ring.AsSpan(start,first));
                if (first < k.Length) y += Dot(k.AsSpan(first),ring);
                if (radio!=null)
                {
                    float q=Dot(k.AsSpan(0,first),quadrature.AsSpan(start,first));
                    if (first<k.Length) q+=Dot(k.AsSpan(first),quadrature);
                    y=radio.Detect(y,q);
                }
                output[i] = Math.Clamp(y * gain, -1, 1);
                Played++;
                pos += step;
            }
        }
    }
}
