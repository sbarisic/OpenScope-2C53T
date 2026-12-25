namespace OpenScope.Streaming;

/// <summary>Estimate repetitive input frequency on the newest uninterrupted
/// run. Use the negotiated clock, never packet arrival times.</summary>
public static class TraceFrequency
{
    public static double? Estimate(Block[] history, double rate, int window = 32768)
        => Estimate(history,rate,window,out _);

    // Reuse the validated threshold for the rising-edge display. A raw
    // five-count range can also come from noise on a quiet input.
    public static double? Estimate(Block[] history, double rate, int window, out byte? weakThreshold)
    {
        weakThreshold=null;
        if (history.Length == 0 || !double.IsFinite(rate) || rate <= 0) return null;
        // A short probe handles fast signals without walking a quarter
        // second of data. If it contains too few edges, use the full span.
        window = Math.Clamp(window, Wire.Samples,2_000_000);
        int start = history.Length-1;
        int size = history[start].Samples.Length;
        for (int target=Math.Min(window,32768); ; target=window)
        {
            while (start > 0 && size < target && history[start].Gap == 0 &&
                   history[start-1].End == history[start].First)
                size += history[--start].Samples.Length;
            if (size < 16) return null;
            var result = Fit(history,start,size,rate,out int edges,out weakThreshold);
            if (edges>=5 || size>=window || size<target || start==0)
            {
                if (size>=512 && result>=rate/8 && !DominantTone(history,size,result.Value/rate))
                    return null;
                return result;
            }
        }
    }

    // A narrow pulse can fall between samples on every other cycle,
    // producing a stable edge fit at half the true frequency. Compare
    // energy at the fitted tone and its nearest harmonic alternatives.
    // Frequencies here are cycles per sample. A true alias is unresolved.
    static bool DominantTone(Block[] history,int size,double f)
    {
        int count=Math.Min(size,1024), remaining=count;
        Span<byte> samples=stackalloc byte[count];
        for (int i=history.Length-1;remaining>0;i--)
        {
            var block=history[i].Samples;
            int n=Math.Min(remaining,block.Length);
            remaining-=n;
            block.AsSpan(block.Length-n).CopyTo(samples[remaining..]);
        }
        int sum=0;
        foreach (byte value in samples) sum+=value;
        double mean=(double)sum/count;
        double power=ToneEnergy(samples,mean,f);
        if (power<=1.075*ToneEnergy(samples,mean,f/2)) return false;
        // Around Fs/3 the folded second harmonic coincides with the tone.
        if (Math.Abs(1-3*f)*count<4) return true;
        return power>1.075*Math.Max(ToneEnergy(samples,mean,2*f),ToneEnergy(samples,mean,(1-f)/2));
    }

    static double ToneEnergy(ReadOnlySpan<byte> data,double mean,double f)
    {
        // Goertzel recurrence. One coefficient per record.
        double coefficient=2*Math.Cos(2*Math.PI*f), a=0, b=0;
        foreach (byte value in data)
        {
            double next=value-mean+coefficient*a-b;
            b=a;
            a=next;
        }
        return a*a+b*b-coefficient*a*b;
    }

    static double? Fit(Block[] history, int start, int size, double rate, out int edges, out byte? weakThreshold)
    {
        edges=0;
        weakThreshold=null;
        var stats=TraceEnvelope.Draw(history,size,1,static (_,_,_,_)=>{});
        int lo=stats.Min, hi=stats.Max;
        if (hi-lo < 4) return null;
        if (hi-lo <= 9)
        {
            // Suppress occasional outliers at either rail of a weak
            // waveform. Use a fixed histogram even for long traces.
            Span<int> bins=stackalloc int[256];
            bins.Clear();
            for (int i=start; i<history.Length; i++)
                foreach (byte value in history[i].Samples) bins[value]++;
            int bottom=lo, top=hi, trim=size/40;
            while (bins[bottom]<=trim) trim-=bins[bottom++];
            trim=size/40;
            while (bins[top]<=trim) trim-=bins[top--];
            if (top-bottom < 4 && hi-lo < 8) return null;
            if (top-bottom is >= 4 and < 8)
            {
                if (size<128) return null;
                int threshold=(bottom+top+1)/2;
                double? fit=Crossings(history,start,size,rate,threshold-0.5,1,false,out edges);
                if (!fit.HasValue || fit>=rate/8 || !Coherent(history,start,stats,fit.Value/rate))
                    return null;
                weakThreshold=(byte)threshold;
                return fit;
            }
        }
        double level = (lo+hi)*0.5;
        double margin = Math.Max(2,(hi-lo)*0.12);
        double? hz=Crossings(history,start,size,rate,level,margin,false,out edges);
        // Near 2.5 samples/cycle the smaller of two alternating peaks
        // can fail to re-arm the hysteresis, producing a very stable
        // half-frequency error. Test for strongly anticorrelated samples
        // and fit both directions around the mean with a narrow deadband.
        if (edges>=32 && edges>=size/6 && HighBand(history,start,stats))
        {
            double mean=stats.Total/(double)stats.Count;
            double? up=Crossings(history,start,size,rate,mean,0.5,false,out _);
            double? down=Crossings(history,start,size,rate,mean,0.5,true,out _);
            if (!up.HasValue || !down.HasValue || Math.Abs(up.Value-down.Value)>0.001*up.Value)
                return null;
            return (up.Value+down.Value)*0.5;
        }
        // Ringing and narrow pulses can spoil one edge direction. Require
        // the same stability on the opposite edge.
        if (hz.HasValue || edges<32) return hz;
        return Crossings(history,start,size,rate,level,margin,true,out _);
    }

    // Require a coherent fundamental with at least 17% of the AC
    // energy. This second check only runs after a stable weak edge fit.
    static bool Coherent(Block[] history,int start,TraceSummary stats,double f)
    {
        double mean=(double)stats.Total/stats.Count;
        double coefficient=2*Math.Cos(2*Math.PI*f), a=0, b=0, total=0;
        for (int i=start;i<history.Length;i++)
            foreach (byte value in history[i].Samples)
            {
                double x=value-mean;
                double next=x+coefficient*a-b;
                b=a;
                a=next;
                total+=x*x;
            }
        return total>0 && 2*(a*a+b*b-coefficient*a*b)>=0.17*total*stats.Count;
    }

    static bool HighBand(Block[] history, int start, TraceSummary stats)
    {
        int center=(int)(stats.Total/stats.Count), previous=0;
        long energy=0, product=0;
        for (int i=start; i<history.Length; i++)
            foreach (byte value in history[i].Samples)
            {
                int sample=value-center;
                energy+=sample*sample;
                product+=previous*sample;
                previous=sample;
            }
        return product < -0.55*energy;
    }

    static double? Crossings(Block[] history, int start, int size, double rate,
        double level, double margin, bool falling, out int edges)
    {
        edges=0;
        byte low=(byte)(falling ? level : level-margin);
        byte high=(byte)Math.Ceiling(falling ? level+margin : level);
        bool ready=false;
        int at=0, previous=0;
        double first=0, last=0, shortest=double.MaxValue, longest=0;
        double sum=0, squares=0, weighted=0;
        for (int i=start; i<history.Length; i++)
        {
            ReadOnlySpan<byte> values=history[i].Samples;
            while (!values.IsEmpty)
            {
                // Vectorized threshold search skips long plateaus without
                // decimating the data or dropping narrow pulses.
                int skip = ready!=falling ? values.IndexOfAnyInRange(high,byte.MaxValue)
                                          : values.IndexOfAnyInRange((byte)0,low);
                if (skip<0)
                {
                    at+=values.Length;
                    previous=values[^1];
                    break;
                }
                at+=skip;
                if (skip>0) previous=values[skip-1];
                int value=values[skip];
                values=values[(skip+1)..];
                if (!ready) ready=true;
                else
                {
                    // The crossing straddles the threshold, including at
                    // block seams. The signed slope handles either direction.
                    double edge = at-1+(level-previous)/(value-previous);
                    sum+=edge;
                    squares+=edge*edge;
                    weighted+=edges*edge;
                    if (edges++ == 0) first=edge;
                    else
                    {
                        shortest=Math.Min(shortest,edge-last);
                        longest=Math.Max(longest,edge-last);
                    }
                    last=edge;
                    ready=false;
                }
                previous=value;
                at++;
            }
        }
        if (edges<5 || last-first < size*0.6 || size-last>size*0.25) return null;
        // Fit sample time against edge index. With just a few samples
        // per cycle, interpolation jitter can dominate an individual
        // interval even when the phase stays coherent across the record.
        double n=edges;
        double variance=(n*n-1)/12;
        double period=(weighted/n-(n-1)*0.5*(sum/n))/variance;
        if (period<1/0.45) return null;
        double residual=squares/n-(sum/n)*(sum/n)-variance*period*period;
        double tolerance=Math.Min(0.25*period,Math.Max(edges<32 ? 0.45 : 0.8,period*0.02));
        if (residual>tolerance*tolerance) return null;
        if (edges<32)
        {
            double limit=Math.Max(1.02,period*0.08);
            if (period-shortest>limit || longest-period>limit) return null;
        }
        else if (shortest<0.25*period || longest>1.8*period) return null;
        return rate/period;
    }

    public static string Format(double frequency) => frequency switch
    {
        >= 1e6 => $"{frequency/1e6:0.####} MHz",
        >= 1e3 => $"{frequency/1e3:0.###} kHz",
        _ => $"{frequency:0.##} Hz"
    };
}
