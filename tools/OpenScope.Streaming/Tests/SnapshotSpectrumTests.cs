using Xunit;

namespace OpenScope.Streaming;

public class SnapshotSpectrumTests
{
    static ScopeSnapshot Frame(byte[] data,uint rate=250000000) =>
        new(1,0,rate,0,false,data) { Ordered=true };

    [Theory]
    [InlineData(256)]
    [InlineData(257)]
    [InlineData(1023)]
    [InlineData(2046)]
    public void RealTransformMatchesDirectDftIncludingNyquist(int length)
    {
        byte[] data=new byte[length];
        new Random(73).NextBytes(data);
        var analyzer=new SnapshotSpectrum();
        analyzer.Analyze(Frame(data));
        var window=Enumerable.Range(0,length)
            .Select(i=>0.5-0.5*Math.Cos(Math.Tau*i/(length-1))).ToArray();
        double gain=window.Sum();
        double mean=data.Select((value,i)=>value*window[i]).Sum()/gain;
        int n=(int)System.Numerics.BitOperations.RoundUpToPowerOf2((uint)length*4);
        Assert.Equal(n/2+1,analyzer.Levels.Length);
        foreach (int k in new[]{0,1,7,n/4-1,n/4,n/4+1,n/2-1,n/2})
        {
            double re=0, im=0;
            for (int i=0;i<length;i++)
            {
                double x=(data[i]-mean)*window[i];
                double angle=Math.Tau*k*i/n;
                re+=x*Math.Cos(angle);
                im-=x*Math.Sin(angle);
            }
            double scale=(k==0 || k==n/2 ? 1 : 2)/(127.5*gain);
            double db=10*Math.Log10(Math.Max(1e-16,(re*re+im*im)*scale*scale));
            Assert.InRange(Math.Abs(analyzer.Levels[k]-db),0,1e-7);
        }
    }

    [Theory]
    [InlineData(2046,250000000,40000000)]
    [InlineData(1023,125000000,26666667)]
    [InlineData(1024,500000,1000)]
    public void ReportsOffBinFrequencyAndFullScaleAmplitude(int n,uint rate,double hz)
    {
        var analyzer=new SnapshotSpectrum();
        var data=Enumerable.Range(0,n).Select(i=>
            (byte)Math.Round(133+64*Math.Cos(Math.Tau*i*hz/rate+0.7))).ToArray();
        analyzer.Analyze(Frame(data,rate));
        Assert.Single(analyzer.Peaks.ToArray());
        var peak=analyzer.Peaks[0];
        Assert.InRange(peak.Hertz,hz-analyzer.BinHz*0.1,hz+analyzer.BinHz*0.1);
        Assert.InRange(peak.Dbfs,-6.04,-5.94);
        Assert.Equal(rate/2.0,(analyzer.Levels.Length-1)*analyzer.BinHz);
    }

    [Fact]
    public void IdentifiesMultipleTonesInStrengthOrderAndResetsBetweenRecords()
    {
        var analyzer=new SnapshotSpectrum();
        var data=Enumerable.Range(0,2046).Select(i=>{
            double angle=Math.Tau*i*16/250;
            return (byte)Math.Round(128+17*Math.Cos(angle)+50*Math.Sin(2*angle)+30*Math.Cos(3*angle));
        }).ToArray();
        analyzer.Analyze(Frame(data));
        Assert.Equal(3,analyzer.Peaks.Length);
        int[] mhz=[32,48,16];
        for (int i=0;i<3;i++)
            Assert.InRange(analyzer.Peaks[i].Hertz,mhz[i]*1e6-2000,mhz[i]*1e6+2000);
        Array.Fill(data,(byte)88);
        analyzer.Analyze(Frame(data));
        Assert.Equal(0,analyzer.Peaks.Length);
        Assert.True(analyzer.Levels.ToArray().All(v=>double.IsFinite(v)&&v<-120));
        analyzer.Analyze(Frame(new byte[1023],125000000));
        Assert.Equal(2049,analyzer.Levels.Length);
        Assert.Equal(0,analyzer.Peaks.Length);
    }

    [Fact]
    public void SnapshotRailsMatchTheStoredOffsetForEachChannel()
    {
        var clean=Frame([4,128,226]);
        var low=Frame([3,5,120]);
        var high=Frame([222,227,111]);
        Assert.False(clean.AtRail);
        Assert.True(low.AtRail);
        Assert.True(high.AtRail);
        Assert.False((clean with { Second=high }).AtRail);
    }

    [Fact]
    public void ContinuousSpectrumUsesExactRateAndClearsAtGaps()
    {
        const double rate=12500000.0/3;
        var samples=Enumerable.Range(0,SnapshotSpectrum.StreamSamples+512)
            .Select(i=>(byte)Math.Round(128+72*Math.Sin(Math.Tau*i*100000/rate))).ToArray();
        var history=samples.Chunk(512).Select((v,i)=>new Block((ulong)i*512,v,0,0)).ToArray();
        history[0].Samples[100]=0; // Outside the most recent window.
        history[1]=history[1] with {Gap=512};
        var a=new SnapshotSpectrum();
        Assert.True(a.AnalyzeRecent(history,rate,out bool rail));
        Assert.False(rail);
        Assert.InRange(a.Peaks[0].Hertz,99998,100002);
        Assert.Equal(rate/2,(a.Levels.Length-1)*a.BinHz);
        history[^1].Samples[51]=227; // Raw stream still has headroom.
        Assert.True(a.AnalyzeRecent(history,rate,out rail));
        Assert.False(rail);
        history[^1].Samples[51]=255;
        Assert.True(a.AnalyzeRecent(history,rate,out rail));
        Assert.True(rail);
        history[^2]=history[^2] with { Gap=1 };
        Assert.False(a.AnalyzeRecent(history,rate,out _));
        Assert.True(a.Levels.IsEmpty && a.Peaks.IsEmpty);
        history[^2]=history[^2] with { Gap=0, First=42 };
        Assert.False(a.AnalyzeRecent(history,rate,out _));
        Assert.False(a.AnalyzeRecent(history[..3],rate,out _));
    }

    [Theory]
    [InlineData(0,4,0,781250)]
    [InlineData(1562500,16,1464843.75,1660156.25)]
    [InlineData(3113000,64,3076171.875,3125000)]
    public void ZoomUsesActualBinFrequencies(double center,int zoom,double low,double high)
    {
        var band=SpectrumBand.Create(6250000,16384,zoom,center);
        Assert.Equal(low,band.Low);
        Assert.Equal(high,band.High);
        Assert.Equal(low,band.FrequencyAt(-1));
        Assert.Equal(high,band.FrequencyAt(2));
        Assert.Equal(center,band.FrequencyAt(band.Position(center)),6);
        Assert.Equal(16384/zoom,band.Last-band.First);
    }

    [Fact]
    public void SnapOnlyTargetsVisiblePeaksWithinEightPixels()
    {
        var band=new SpectrumBand(1200,2200,10);
        SpectralPeak[] peaks=[new(11990,-1),new(16290,-2),new(16380,-4)];
        Assert.Equal(12000,band.Tune(0,1001,peaks));
        Assert.Equal(16380,band.Tune(.437,1001,peaks));
        Assert.Equal(16370,band.Tune(.437,1001,[]));
        Assert.Equal(16470,band.Tune(.447,1001,peaks));
    }

    [Fact]
    public void ZoomFindsAWeakerCarrierEvenWhenThreeLouderSignalsAreOutside()
    {
        const double rate=6250000;
        var samples=Enumerable.Range(0,SnapshotSpectrum.StreamSamples).Select(i=>{
            double Sine(double hz) => Math.Sin(Math.Tau*i*hz/rate);
            return (byte)Math.Round(128+44*Sine(800000)+35*Sine(500000)+25*Sine(300000)+9*Sine(100000));
        }).ToArray();
        Block[] blocks=[new(0,samples,0,0)];
        var a=new SnapshotSpectrum();
        Assert.True(a.AnalyzeRecent(blocks,rate,out _));
        Assert.Equal(3,a.Peaks.Length);
        Assert.All(a.Peaks.ToArray(),p=>Assert.True(p.Hertz>250000));
        var all=a.Levels.ToArray();
        Assert.True(a.AnalyzeRecent(blocks,rate,out _,64,100000));
        Assert.Equal(SnapshotSpectrum.StreamBand(rate,64,100000),a.Band);
        Assert.Equal(all,a.Levels.ToArray());
        Assert.Equal(all[a.Band.First..(a.Band.Last+1)],a.VisibleLevels.ToArray());
        Assert.Single(a.Peaks.ToArray());
        Assert.InRange(a.Peaks[0].Hertz,99998,100002);
        Assert.False(a.AnalyzeRecent([],rate,out _,64,100000));
        Assert.True(a.VisibleLevels.IsEmpty && a.Peaks.IsEmpty);
        a.Analyze(Frame(samples[..1023]));
        Assert.Equal(0,a.Band.First);
        Assert.Equal(a.Levels.Length,a.VisibleLevels.Length);
    }

    [Fact]
    public void AutomaticRatesDistinguishTheTwoRenderingWorkloads()
    {
        var time=new Qualification("pc",1,Workload.Combined,3);
        var fft=new Qualification("pc",1,Workload.Spectrum|Workload.Disk|Workload.Audio,5);
        Assert.Equal(50,Qualification.Choose([time],"pc",1,Workload.Spectrum));
        Assert.Equal(50,Qualification.Choose([fft],"pc",1,Workload.Plot));
        Assert.Equal(5,Qualification.Choose([time,fft],"pc",1,Workload.Spectrum|Workload.Audio));
    }

    [Fact]
    public void DoesNotLabelBroadbandNoiseOrInventAnUnverifiedClock()
    {
        var analyzer=new SnapshotSpectrum();
        var rng=new Random(42);
        foreach (int n in new[]{256,1023,2046})
        {
            var samples=new byte[n];
            for (int i=0;i<20;i++)
            {
                rng.NextBytes(samples);
                analyzer.Analyze(Frame(samples));
                Assert.Equal(0,analyzer.Peaks.Length);
            }
        }
        var record=Frame(new byte[1024]);
        Assert.False(SnapshotSpectrum.Supports(record with { Rate=0 }));
        Assert.False(SnapshotSpectrum.Supports(record with { Ordered=false }));
        Assert.Throws<ArgumentException>(()=>analyzer.Analyze(record with { Samples=[] }));
    }
}
