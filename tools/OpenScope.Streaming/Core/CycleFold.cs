namespace OpenScope.Streaming;

/// <summary>Horizontal coordinates for a single record folded at its
/// fundamental. No resampling, interpolation or cross-record history.</summary>
public readonly record struct CycleFold(double Step, double Offset)
{
    public double Position(int index) => Wrap(Offset + index * Step);

    static double Wrap(double phase) => phase - Math.Floor(phase);
    static double Difference(double a,double b) => Wrap(a-b+0.5)-0.5;

    public static CycleFold? Fit(ScopeSnapshot record, double? frequency)
    {
        if (!record.Ordered || record.Rate==0 || frequency is not >0) return null;
        ReadOnlySpan<byte> values=record.Samples;
        double step=frequency.Value/record.Rate;
        if (values.Length<256 || step*values.Length<16 || step>0.45) return null;
        int half=values.Length/2;
        // Correct small errors in the edge fit using the phase drift
        // between equal halves. Reject larger changes or a weak tone.
        double a=Phase(values[..half],step,0);
        double b=Phase(values[half..(2*half)],step,half);
        double drift=Difference(b,a);
        if (!double.IsFinite(drift) || Math.Abs(drift)>0.20) return null;
        step+=drift/half;
        if (step*values.Length<16 || step>0.45) return null;
        double phase=Phase(values,step,0);
        if (!double.IsFinite(phase)) return null;
        for (int i=0;i<4;i++)
        {
            int start=i*values.Length/4, end=(i+1)*values.Length/4;
            double local=Phase(values[start..end],step,start);
            if (!double.IsFinite(local) || Math.Abs(Difference(local,phase))>0.035) return null;
        }
        // Put the rising zero of the fitted fundamental at one quarter.
        return new(step, Wrap(phase+0.25));
    }

    static double Phase(ReadOnlySpan<byte> data,double step,int start)
    {
        double sum=0;
        foreach (byte value in data) sum+=value;
        double mean=sum/data.Length, energy=0, sine=0, cosine=0;
        var (s,c)=Math.SinCos(Math.Tau*start*step);
        var (ds,dc)=Math.SinCos(Math.Tau*step);
        foreach (byte value in data)
        {
            double sample=value-mean;
            energy+=sample*sample;
            sine+=sample*s;
            cosine+=sample*c;
            (s,c)=(s*dc+c*ds,c*dc-s*ds);
        }
        if (energy==0 || 2*(sine*sine+cosine*cosine)<0.20*data.Length*energy)
            return double.NaN;
        return Math.Atan2(cosine,sine)/Math.Tau;
    }
}
