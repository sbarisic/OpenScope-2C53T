using Xunit;

namespace OpenScope.Streaming;

public class SnapshotSpectrumTests
{
    static ScopeSnapshot Frame(byte[] data,uint rate=250000000) =>
        new(1,0,rate,0,false,data) { Ordered=true };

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
