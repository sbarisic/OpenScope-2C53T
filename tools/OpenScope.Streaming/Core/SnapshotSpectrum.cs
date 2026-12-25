using System.Numerics;

namespace OpenScope.Streaming;

public readonly record struct SpectralPeak(double Hertz, double Dbfs);

/// <summary>Inclusive FFT bin limits shared by the graph, tick marks and tuning cursor.</summary>
public readonly record struct SpectrumBand(int First, int Last, double BinHz)
{
    public double Low => First*BinHz;
    public double High => Last*BinHz;

    public static SpectrumBand Create(double rate, int nyquistBin, int zoom=1, double centerHz=0)
    {
        if (zoom<1 || zoom>nyquistBin) throw new ArgumentOutOfRangeException(nameof(zoom));
        if (!double.IsFinite(rate) || rate<=0 || !double.IsFinite(centerHz))
            throw new ArgumentException("Expected a finite carrier and positive sample rate.");
        double step=rate/(2*nyquistBin);
        int width=nyquistBin/zoom;
        int first=(int)Math.Round(Math.Clamp(centerHz/step-width/2.0,0,nyquistBin-width));
        return new(first,first+width,step);
    }

    public double FrequencyAt(double fraction) => Low+Math.Clamp(fraction,0,1)*(High-Low);
    public double Position(double hz) => (hz-Low)/(High-Low);

    public double Tune(double fraction, int width, ReadOnlySpan<SpectralPeak> peaks)
    {
        if (width<2) throw new ArgumentOutOfRangeException(nameof(width));
        double target=FrequencyAt(fraction), hz=target, nearest=8*(High-Low)/(width-1);
        foreach (var peak in peaks)
        {
            double d=Math.Abs(peak.Hertz-target);
            if (d>nearest || peak.Hertz<Low || peak.Hertz>High) continue;
            nearest=d;
            hz=peak.Hertz;
        }
        return Math.Round(hz);
    }
}

/// <summary>One uniformly sampled record. No phase or history is shared
/// across captures. Reuse the work buffers for the next display frame.</summary>
public sealed class SnapshotSpectrum
{
    Complex[] bins=[], roots=[];
    double[] window=[], levels=[];
    public const int StreamSamples=8192;
    public static SpectrumBand StreamBand(double rate,int zoom,double centerHz) =>
        SpectrumBand.Create(rate,FftLength(StreamSamples)/2,zoom,centerHz);
    static int FftLength(int samples) => (int)BitOperations.RoundUpToPowerOf2((uint)samples*4);
    byte[] recent=[];
    double gain;
    readonly SpectralPeak[] peaks=new SpectralPeak[3];
    int count;
    public ReadOnlySpan<double> Levels => BinHz>0 ? levels : [];
    public ReadOnlySpan<SpectralPeak> Peaks => peaks.AsSpan(0,count);
    public SpectrumBand Band { get; private set; }
    public double BinHz => Band.BinHz;
    public ReadOnlySpan<double> VisibleLevels => Levels.IsEmpty ? [] : Levels[Band.First..(Band.Last+1)];

    public static bool Supports(ScopeSnapshot record) =>
        record.Ordered && record.Rate!=0 && record.Samples.Length is >=256 and <=2048;

    public void Analyze(ScopeSnapshot record)
    {
        if (!Supports(record)) throw new ArgumentException("Expected a time-ordered scope record with a known rate.");
        TransformRecord(record.Samples,record.Rate,1,0);
    }

    // One FFT needs one continuous sample clock. An explicit gap on the
    // first used block is fine if all needed samples follow the gap.
    public bool AnalyzeRecent(Block[] history,double rate,out bool atRail,int zoom=1,double centerHz=0)
    {
        atRail=false;
        count=0;
        Band=default;
        if (history.Length==0 || !double.IsFinite(rate) || rate<=0) return false;
        if (recent.Length==0) recent=new byte[StreamSamples];
        int need=StreamSamples;
        for (int i=history.Length-1;i>=0 && need>0;i--)
        {
            var b=history[i];
            if (i<history.Length-1 && (history[i+1].Gap!=0 || b.End!=history[i+1].First)) return false;
            int take=Math.Min(need,b.Samples.Length);
            need-=take;
            b.Samples.AsSpan(b.Samples.Length-take).CopyTo(recent.AsSpan(need));
        }
        if (need!=0) return false;
        atRail=recent.AsSpan().IndexOfAny((byte)0,(byte)255)>=0;
        TransformRecord(recent,rate,zoom,centerHz);
        return true;
    }

    void TransformRecord(ReadOnlySpan<byte> data,double rate,int zoom,double centerHz)
    {
        if (window.Length!=data.Length) Prepare(data.Length);
        int n=2*(bins.Length-1);
        Band=SpectrumBand.Create(rate,n/2,zoom,centerHz);
        count=0;
        double mean=0;
        for (int i=0;i<data.Length;i++) mean+=data[i]*window[i];
        mean/=gain;
        // Real ADC input: transform even and odd samples together in a
        // half-length complex FFT, retaining the original zero padding.
        int pairs=data.Length/2;
        for (int i=0;i<pairs;i++)
            bins[i]=new((data[2*i]-mean)*window[2*i],(data[2*i+1]-mean)*window[2*i+1]);
        if ((data.Length&1)!=0) bins[pairs++]=new((data[^1]-mean)*window[^1],0);
        Array.Clear(bins,pairs,n/2-pairs);
        TransformReal();

        // A sine spanning 255 codes peak to peak is 0 dBFS. DC and
        // Nyquist have no negative-frequency partner to fold in.
        double scale=2/(127.5*gain), total=0;
        for (int k=0;k<levels.Length;k++)
        {
            Complex v=bins[k];
            double power=(v.Real*v.Real+v.Imaginary*v.Imaginary)*scale*scale;
            total+=power;
            if (k==0 || k==n/2) power*=0.25;
            levels[k]=10*Math.Log10(Math.Max(1e-16,power));
        }
        // Exclude the two end lobes from peak labels, but display every
        // bin. A noise floor and a power-share test reject broad noise.
        int guard=(int)Math.Ceiling(2.0*n/data.Length);
        double threshold=Math.Max(-48,10*Math.Log10(total*16/levels.Length));
        for (int k=guard;k<=n/2-guard;k++)
        {
            double mid=levels[k], left=levels[k-1], right=levels[k+1];
            if (mid<threshold || mid<left || mid<=right) continue;
            // Fit a parabola to adjacent log magnitudes. Zero padding
            // refines the peak location, not the physical resolution.
            double shift=0.5*(left-right)/(left-2*mid+right);
            var peak=new SpectralPeak((k+shift)*BinHz,mid-0.25*(left-right)*shift);
            if (peak.Hertz<Band.Low || peak.Hertz>Band.High) continue;
            int at=count;
            while (at>0 && peaks[at-1].Dbfs<peak.Dbfs) at--;
            if (at==peaks.Length) continue;
            if (count<peaks.Length) count++;
            for (int i=count-1;i>at;i--) peaks[i]=peaks[i-1];
            peaks[at]=peak;
        }
    }

    void Prepare(int samples)
    {
        int n=FftLength(samples);
        bins=new Complex[n/2+1];
        roots=new Complex[n/2];
        levels=new double[n/2+1];
        window=new double[samples];
        gain=0;
        for (int i=0;i<samples;i++)
        {
            window[i]=0.5-0.5*Math.Cos(Math.Tau*i/(samples-1));
            gain+=window[i];
        }
        for (int i=0;i<roots.Length;i++)
            roots[i]=Complex.FromPolarCoordinates(1,-Math.Tau*i/n);
    }

    void TransformReal()
    {
        int n=bins.Length-1; // reserve the last element for Nyquist
        for (int i=1,j=0;i<n;i++)
        {
            int bit=n>>1;
            for (;(j&bit)!=0;bit>>=1) j^=bit;
            j^=bit;
            if (i<j) (bins[i],bins[j])=(bins[j],bins[i]);
        }
        for (int width=2;width<=n;width*=2)
        {
            int half=width/2, step=2*n/width;
            for (int i=0;i<n;i+=width)
                for (int k=0;k<half;k++)
                {
                    Complex u=bins[i+k], v=bins[i+k+half]*roots[k*step];
                    bins[i+k]=u+v;
                    bins[i+k+half]=u-v;
                }
        }

        // Z[k] = E[k] + i O[k]. Pair it with conj(Z[n-k]) to separate
        // the even and odd transforms, then apply the full-length roots.
        var dc=bins[0];
        bins[0]=dc.Real+dc.Imaginary;
        bins[n]=dc.Real-dc.Imaginary;
        bins[n/2]=Complex.Conjugate(bins[n/2]);
        for (int k=1;k<n/2;k++)
        {
            Complex z=bins[k], mirror=Complex.Conjugate(bins[n-k]);
            Complex even=(z+mirror)*0.5;
            Complex diff=z-mirror;
            Complex odd=new Complex(diff.Imaginary*0.5,-diff.Real*0.5)*roots[k];
            bins[k]=even+odd;
            bins[n-k]=Complex.Conjugate(even-odd);
        }
    }
}
