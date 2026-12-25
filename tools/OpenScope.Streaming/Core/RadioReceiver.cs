using System.Runtime.CompilerServices;

namespace OpenScope.Streaming;

public enum AudioMode { Direct, AM, NarrowFM }

public readonly record struct RadioTuning(AudioMode Mode, double CarrierHz)
{
    public const int GuardHz = 12_000;
    public bool ValidFor(double rate) => Mode==AudioMode.Direct ||
        (Mode is AudioMode.AM or AudioMode.NarrowFM && double.IsFinite(CarrierHz) &&
         CarrierHz>=GuardHz && CarrierHz<=rate/2-GuardHz);
}

// Mix the real ADC stream to complex baseband, then integrate and decimate.
// The audio resampler provides the final 8 kHz low-pass on both I and Q.
// No per-block phase reset or rounding to a whole number of input blocks.
internal sealed class RadioReceiver
{
    static readonly short[] sine = Enumerable.Range(0,65536)
        .Select(i=>(short)Math.Round(32767*Math.Sin(Math.Tau*i/65536))).ToArray();
    readonly AudioMode mode;
    readonly uint increment;
    readonly int divisor;
    readonly float scale;
    uint phase;
    int count;
    Cic i, q;
    bool valid;
    double prevI, prevQ, previous, dc;
    public double Rate { get; }

    // Four CIC sections, differential delay one. The integrators wrap
    // modulo 2^64. Their differences recover the exact signed sum since
    // 128 * 32767 * 65^4 fits in a long even at the highest native rate.
    struct Cic
    {
        long a,b,c,d,da,db,dc,dd;

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public void Add(int sample)
        {
            unchecked { a+=sample; b+=a; c+=b; d+=c; }
        }

        public long Sample()
        {
            unchecked
            {
                long first=d-da; da=d;
                long second=first-db; db=first;
                long third=second-dc; dc=second;
                long fourth=third-dd; dd=third;
                return fourth;
            }
        }
    }

    public RadioReceiver(RadioTuning tuning, double rate)
    {
        if (!tuning.ValidFor(rate) || rate<Wire.Rate || rate>Wire.Clock/2)
            throw new ArgumentOutOfRangeException(nameof(tuning),"Carrier must be at least 12 kHz from DC and Nyquist");
        mode=tuning.Mode;
        divisor=(int)(rate/96000);
        Rate=rate/divisor;
        increment=(uint)Math.Round(tuning.CarrierHz/rate*4294967296.0);
        scale=(float)(2.0/(32767*128*Math.Pow(divisor,4)));
    }

    public void Reset()
    {
        count=0; phase=0;
        i=q=default;
        ResetDetector();
    }

    public void ResetDetector()
    {
        valid=false;
        previous=dc=prevI=prevQ=0;
    }

    [MethodImpl(MethodImplOptions.AggressiveOptimization)]
    public void Add(ReadOnlySpan<byte> input, float[] real, float[] imag, ref long head)
    {
        foreach (byte value in input)
        {
            int bin=(int)(phase>>16);
            phase=unchecked(phase+increment);
            int sample=value-128;
            i.Add(sample*sine[(bin+16384)&65535]);
            q.Add(-sample*sine[bin]);
            if (++count<divisor) continue;
            count=0;
            int at=(int)(head++ & (real.Length-1));
            real[at]=scale*i.Sample();
            imag[at]=scale*q.Sample();
        }
    }

    public float Detect(double x, double y)
    {
        double power=x*x+y*y, sample;
        if (mode==AudioMode.AM) sample=Math.Sqrt(power);
        else
        {
            // Gate the discriminator on very weak carriers. An arbitrary
            // phase after a gap must not turn into a full-scale impulse.
            if (power<0.0001) { ResetDetector(); return 0; }
            // There is no phase difference until we have two samples.
            // atan2(±0,-0) may return ±pi on the first observation.
            if (prevI==0 && prevQ==0)
            {
                prevI=x; prevQ=y;
                return 0;
            }
            sample=Math.Atan2(y*prevI-x*prevQ,x*prevI+y*prevQ)*
                (AudioMonitor.OutputRate/(Math.Tau*10000));
            prevI=x; prevQ=y;
            // Phase jumps on retuning can imply instantaneous deviations
            // outside the receiver passband. Hold the last audio sample.
            if (Math.Abs(sample)>0.8) return (float)dc;
        }
        if (!valid)
        {
            valid=true;
            previous=sample;
            return 0;
        }
        dc=sample-previous+0.9974*dc;
        previous=sample;
        return (float)dc;
    }
}
