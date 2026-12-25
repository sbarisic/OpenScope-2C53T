using Xunit;

namespace OpenScope.Streaming;

public class CycleFoldTests
{
    const uint Rate=125000000;
    static ScopeSnapshot Tone(double frequency, double shift=0)
        => new(5,0,Rate,10,false,Enumerable.Range(0,1023)
            .Select(i=>(byte)Math.Round(128+85*Math.Sin(Math.Tau*(i*frequency/Rate+shift)))).ToArray())
            { Ordered=true };

    [Theory]
    [InlineData(40000000,0.027)]
    [InlineData(2075000,-0.01)]
    [InlineData(31250000,0.4)]
    [InlineData(51403219,-0.19)]
    public void CorrectSmallFitDriftWithoutMovingSamples(double frequency,double shift)
    {
        var record=Tone(frequency,shift);
        var original=record.Samples.ToArray();
        var result=CycleFold.Fit(record,frequency+8000);
        Assert.True(result.HasValue);
        Assert.InRange(Math.Abs(result.Value.Step*Rate-frequency),0,1000);
        for (int i=0;i<record.Samples.Length;i++)
        {
            double phase=result.Value.Position(i);
            Assert.InRange(phase,0,1);
            double expected=128+85*Math.Sin(Math.Tau*(phase-0.25));
            Assert.InRange(Math.Abs(expected-record.Samples[i]),0,4);
        }
        Assert.Equal(original,record.Samples);
    }

    [Fact]
    public void RejectsUnreliableClockAndPhaseJumps()
    {
        var tone=Tone(40e6);
        Assert.Null(CycleFold.Fit(tone,null));
        Assert.Null(CycleFold.Fit(tone,double.NaN));
        Assert.Null(CycleFold.Fit(tone,58e6));
        Assert.Null(CycleFold.Fit(tone,1e6));
        Assert.Null(CycleFold.Fit(tone with {Ordered=false},40e6));
        Assert.Null(CycleFold.Fit(tone with {Rate=0},40e6));
        Assert.Null(CycleFold.Fit(tone with {Samples=new byte[1023]},40e6));
        Tone(40e6,0.21).Samples.AsSpan(300,220).CopyTo(tone.Samples.AsSpan(300));
        Assert.Null(CycleFold.Fit(tone,40e6));
    }

    [Theory]
    [InlineData(1,1)]
    [InlineData(43,65)]
    [InlineData(1000,401)]
    public void SnapshotRasterKeepsRailsInTheirOwnPane(int width,int height)
    {
        var record=Tone(40e6);
        Array.Fill(record.Samples,(byte)0);
        var other=Tone(40e6);
        Array.Fill(other.Samples,(byte)255);
        var raster=new TraceRaster();
        foreach (int span in new[]{1023,512,32})
        {
            var pixels=raster.Snapshot(record with { Second=other },span,width,height);
            int split=height/2*width;
            if (split>0) Assert.Contains(pixels[..split],p=>p!=0);
            Assert.Contains(pixels[split..],p=>p!=0);
            foreach (var color in pixels[..split]) Assert.Equal(color>>24,(color>>16)&255);
            foreach (var color in pixels[split..]) Assert.Equal(color>>24,color&255);
            Assert.DoesNotContain(raster.Snapshot(record,span,width,height),p=>(p&255)>(p>>24)/2);
        }
        Assert.Throws<ArgumentOutOfRangeException>(()=>raster.Snapshot(record,1024,width,height));
    }

    [Fact]
    public void SparseCoherentPhasesStaySeparateAndAligned()
    {
        var record=Tone(Rate/4) with { Second=Tone(Rate/4,0.25) with {Channel=1} };
        var raster=new TraceRaster();
        uint[] pixels=raster.Fold(record,new CycleFold(0.25,0.125),161,202);
        for (int x=0;x<161;x++)
        {
            bool painted=Enumerable.Range(0,202).Any(y=>pixels[y*161+x]!=0);
            Assert.Equal(Math.Abs(x%40-20)<=1,painted);
        }
        Assert.Equal(0xFFFFCB69u,pixels[50*161+20]);
        Assert.Equal(0xFF62CBFFu,pixels[118*161+20]);
        Assert.All(raster.Fold(record,new CycleFold(0.25,0.125),1,1),p=>Assert.NotEqual(0u,p));
    }
}
