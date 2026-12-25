namespace OpenScope.Streaming;

// Matches firmware/src/dsp/ch1_pair.h. Parse has already discarded byte 0
// of each record. Never infer the route from the similarity of two traces.
internal static class Ch1Lanes
{
    internal static ScopeSnapshot Combine(ScopeSnapshot a, ScopeSnapshot b)
    {
        static bool Valid(ScopeSnapshot lane) =>
            lane is { Rate:125_000_000, HeadSkip:1, Timebase:<=4, Ordered:true,
                      Samples.Length:1023, Second:null, RawLanes:null } &&
            (lane.Flags&0x9a)==2 && lane.Id!=0 && (lane.Id&1)==0;
        if (!Valid(a) || !Valid(b) || a.Channel!=0 || b.Channel!=1 ||
            a.Id!=b.Id || a.Timebase!=b.Timebase)
            throw new InvalidDataException("Invalid CH1 lane pair");

        ReadOnlySpan<int> taps=[11,-67,211,-609,15975,666,-221,69,-11];
        byte[] left=a.Samples, right=b.Samples;
        int n=left.Length;
        byte[] combined=new byte[2*n];
        long sa=0, sb=0;
        for (int i=0;i<n;++i) { sa+=left[i]; sb+=right[i]; }
        int bias=(int)((sa*16384-sb*16024)/n);
        for (int i=0;i<n;++i)
        {
            int acc=bias+8192;
            if (i>=4 && i+4<n)
            {
                for (int j=0;j<taps.Length;++j) acc+=right[i-4+j]*taps[j];
            }
            else acc+=right[i]*16024;
            combined[i*2]=left[i];
            combined[i*2+1]=(byte)Math.Clamp(acc>>14,0,227);
        }
        return a with { Rate=250_000_000, HeadSkip=2, Samples=combined, Provisional=true,
                        RawLanes=a with { Second=b } };
    }
}
