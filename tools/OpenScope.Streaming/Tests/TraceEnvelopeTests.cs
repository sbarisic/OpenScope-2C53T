using Xunit;

namespace OpenScope.Streaming;

public class TraceEnvelopeTests
{
    [Fact]
    public void AmbiguousNarrowPulsesCannotClaimHalfTheFrequency()
    {
        foreach (int centre in new[]{24,128,224})
        {
            // One high sample every five is also a possible undersampled
            // pulse train at twice the rate. Both tones have equal energy.
            byte[] x=Enumerable.Range(0,1023)
                .Select(i=>(byte)(centre+(i%5==0 ? 20 : -20))).ToArray();
            Assert.Null(TraceFrequency.Estimate([new(0,x,0,0)],125_000_000));
        }
    }

    [Fact]
    public void FallingEdgesCanRecoverFromOneMissedRearm()
    {
        byte[] signal=Enumerable.Range(0,1023).Select(i=>(byte)((i%4) switch
        {
            0 => i==500 ? 120 : 70,
            1 => 180, 2 => 180, _ => 120
        })).ToArray();
        var result=TraceFrequency.Estimate([new(0,signal,0,0)],125_000_000);
        Assert.NotNull(result);
        Assert.InRange(result.Value,31_240_000,31_260_000);
    }

    [Theory]
    [InlineData(40_000_000)]
    [InlineData(50_000_000)]
    [InlineData(54_000_000)]
    [InlineData(60_000_000)]
    public void FastRecordChecksBothEdgesAndKeepsNyquistGuard(double hz)
    {
        const double clock=125_000_000;
        for (int phase=0;phase<32;phase++)
        {
            var samples=Enumerable.Range(0,1023).Select(i=>
                (byte)Math.Round(128+75*Math.Sin(2*Math.PI*(i*hz/clock+phase/32.0)))).ToArray();
            var value=TraceFrequency.Estimate([new(0,samples,0,0)],clock);
            if (hz>clock*0.45) Assert.Null(value);
            else
            {
                Assert.NotNull(value);
                Assert.InRange(value.Value,hz*0.9998,hz*1.0002);
            }
        }
    }

    [Theory]
    [InlineData(250000, 61.0)]
    [InlineData(12500000.0/3, 64400.0)]
    [InlineData(12500000.0/3, 1000000.0)]
    [InlineData(12500000.0/3, 1500000.0)]
    public void FrequencyUsesClockAndStableCrossings(double rate, double hz)
    {
        foreach (bool square in new[]{true,false})
        {
            var bytes = Enumerable.Range(0,32768).Select(i =>
            {
                double x=Math.Sin(2*Math.PI*hz*i/rate+0.152);
                return (byte)(128+90*(square?Math.Sign(x):x));
            }).ToArray();
            Block[] history=bytes.Chunk(512).Select((b,i)=>new Block((ulong)i*512,b,0,0)).ToArray();
            double? result=TraceFrequency.Estimate(history,rate);
            Assert.NotNull(result);
            Assert.InRange(result.Value,hz*0.9998,hz*1.0002);
        }
    }

    [Theory]
    [InlineData(50)]
    [InlineData(137)]
    public void SlowInputAtFastRateUsesLongContiguousHistory(int hz)
    {
        const int rate=6250000;
        var data=Enumerable.Range(0,rate/4).Select(i =>
            (byte)(128+90*Math.Cos(2*Math.PI*hz*i/rate))).ToArray();
        Block[] history=data.Chunk(512).Select((b,i)=>new Block((ulong)i*512,b,0,0)).ToArray();
        Assert.Null(TraceFrequency.Estimate(history,rate,32768));
        double? frequency=TraceFrequency.Estimate(history,rate,data.Length);
        Assert.NotNull(frequency);
        Assert.InRange(frequency.Value,hz-0.01,hz+0.01);
        history[^100]=history[^100] with {Gap=512};
        Assert.Null(TraceFrequency.Estimate(history,rate,data.Length));
    }

    [Theory]
    [InlineData(0, 156)]
    [InlineData(129, 313)]
    [InlineData(250, 562)]
    public void WeakPeriodicPlateausShareAValidatedRisingThreshold(int bottom,int highSamples)
    {
        var random=new Random(31);
        var data=Enumerable.Range(0,32768).Select(i =>
        {
            int value=bottom+(i%625<highSamples ? 4 : 0)+random.Next(2);
            if (i%109==0 && i%625>=highSamples) value=Math.Max(0,bottom-1);
            return (byte)value;
        }).ToArray();
        Block[] history=data.Chunk(512).Select((v,i)=>new Block((ulong)i*512,v,0,0)).ToArray();
        double? hz=TraceFrequency.Estimate(history,6250000,data.Length,out var threshold);
        Assert.NotNull(hz);
        Assert.InRange(hz.Value,9999,10001);
        Assert.Equal((byte)(bottom+3),threshold);
        Assert.Null(TraceEnvelope.RisingDelay(history,1250));
        Assert.Equal((data.Length-938)%625,TraceEnvelope.RisingDelay(history,1250,threshold));
        history[^3]=history[^3] with {Gap=512};
        Assert.Null(TraceFrequency.Estimate(history,6250000,data.Length,out var afterGap));
        Assert.Null(afterGap);
        Assert.Null(TraceEnvelope.RisingDelay(history,1250,afterGap));
    }

    [Fact]
    public void WeakEdgeFitRejectsSparseGlitchesAndUndersampledPulses()
    {
        // At 1/16 duty the edge fit is perfect but the fundamental
        // accounts for less than 17% of the AC energy.
        foreach (int period in new[]{16,6})
        {
            byte[] wave=Enumerable.Range(0,32768).Select(i =>
                (byte)(i%period==0 ? 134 : 129)).ToArray();
            Assert.Null(TraceFrequency.Estimate([new(0,wave,0,0)],6250000,wave.Length,out var threshold));
            Assert.Null(threshold);
        }
    }

    [Fact]
    public void FrequencyRejectsGapsNoiseAndAliasingBoundary()
    {
        double? Estimate(byte[] x) => TraceFrequency.Estimate([new(0,x,0,0)],250000);
        var random = new Random(11);
        byte[] noisy = new byte[32768];
        random.NextBytes(noisy);
        Assert.Null(Estimate(noisy));
        Assert.Null(Estimate(noisy.Select(x=>(byte)(128+x%7)).ToArray()));
        Assert.Null(Estimate(noisy.Select((x,i)=>(byte)(i%2*200)).ToArray()));
        byte[] wave=Enumerable.Range(0,2048).Select(i=>(byte)(i%16<8?10:230)).ToArray();
        Assert.Equal(15625.0,Estimate(wave));
        Assert.Null(TraceFrequency.Estimate([new(0,wave,0,0),new(2560,wave[..32],512,1)],250000));
        Assert.Null(TraceFrequency.Estimate([new(0,wave,0,0),new(2560,wave[..32],0,0)],250000));
        Assert.Null(Estimate([..wave,..new byte[2000]]));
        // Almost constant edge spacings, yet phase drifts many cycles.
        var chirp=Enumerable.Range(0,32768)
            .Select(i=>(byte)(128+90*Math.Sin(2*Math.PI*(i/16.0+i*(double)i/50000000)))).ToArray();
        Assert.Null(Estimate(chirp));
    }

    [Fact]
    public void RasterKeepsExtremaAndNeverConnectsAcrossLoss()
    {
        var raster = new TraceRaster();
        var (pixels,stats) = raster.Draw([new(0,[0,0,255,255],0,0), new(6,[0,0],2,0)],8,4,256,0);
        Assert.Equal(new TraceSummary(6,510,0,255),stats);
        Assert.NotEqual(0u,pixels[4*255]);
        Assert.NotEqual(0u,pixels[1]);
        Assert.NotEqual(0u,pixels[128*4]);
        Assert.NotEqual(0u,pixels[127*4+1]);
        for (int y=0;y<256;y++) Assert.Equal(0u,pixels[4*y+2]);
        Assert.Equal(0u,pixels[4*128+3]);
        Assert.NotEqual(0u,pixels[4*255+3]);
        (pixels,stats)=raster.Draw([new(0,[255],0,0),new(2,[0],1,0)],3,1,256,0);
        Assert.Equal(0u,pixels[128]);
        Assert.NotEqual(0u,pixels[0]);
        Assert.NotEqual(0u,pixels[255]);
        Assert.Equal(0u,raster.Draw([],3,1,256,0).Pixels[0]);
    }

    [Theory]
    [InlineData(0)]
    [InlineData(1)]
    [InlineData(93)]
    [InlineData(511)]
    [InlineData(520)]
    public void RisingEdgeAndStatisticsUseSameWindow(int shift)
    {
        const int span = 2200, period = 768;
        byte[] raw = Enumerable.Range(0, 16384 + shift)
            .Select(i => (byte)(i % period < period/2 ? 200 : 80)).ToArray();
        Block[] history = raw.Chunk(512).Select((b,i)=>new Block((ulong)i*512,b,0,0)).ToArray();
        int expected = (raw.Length - span * 3 / 4) % period;
        Assert.Equal(expected, TraceEnvelope.RisingDelay(history,span));
        var trace = new List<int>();
        var s = TraceEnvelope.Draw(history, span, span, (_,lo,hi,_) =>
        {
            Assert.Equal(lo,hi);
            trace.Add(lo);
        }, expected);
        Assert.Equal(80,trace[span/4-1]);
        Assert.Equal(200,trace[span/4]);
        Assert.Equal(span,s.Count);
        Assert.Equal(trace.Sum(),s.Total);
        Assert.Equal(raw.Skip(raw.Length-span-expected).Take(span).Select(b=>(int)b),trace);
    }

    [Fact]
    public void NoTriggerAcrossLossOrSmallNoise()
    {
        Block[] history = [new(0, new byte[512], 0, 0),
            new(1024, Enumerable.Repeat((byte)245,512).ToArray(), 512, 1)];
        Assert.Null(TraceEnvelope.RisingDelay(history, 600));
        history[1] = new(512, history[1].Samples, 0, 0);
        Assert.Equal(62,TraceEnvelope.RisingDelay(history,600));
        Array.Fill(history[1].Samples,(byte)3);
        Assert.Null(TraceEnvelope.RisingDelay(history,600));
        Assert.Null(TraceEnvelope.RisingDelay([],600));
    }

    [Theory]
    [InlineData(2, 1024)]
    [InlineData(625000, 1130)]
    [InlineData(700011, 2047)]
    [InlineData(2048, 32)]
    [InlineData(2048, 31)]
    [InlineData(19231, 33)]
    [InlineData(30000, 1)]
    [InlineData(514, 513)]
    public void MatchesEverySampleAcrossGaps(int span, int width)
    {
        Random random = new(70);
        List<Block> blocks = new();
        ulong pos = 1UL << 42;
        for (int i=0; i<1230; i++)
        {
            byte[] data = new byte[512];
            random.NextBytes(data);
            ulong gap = i % 23 == 2 ? 512UL : 0;
            blocks.Add(new(pos+gap, data, gap, 0));
            pos += gap + 512;
        }
        var actual = new List<(int,int,int,bool)>();
        var summary = TraceEnvelope.Draw(blocks.ToArray(), span, width, (x,lo,hi,f) => actual.Add((x,lo,hi,f)));
        List<(int,int,int,bool)> expected = new();
        int n=0, min=255, max=0;
        long total=0;
        foreach (var b in blocks)
        {
            for (int i=0; i<b.Samples.Length; i++)
            {
                long t = (long)b.First + i - ((long)pos - span);
                if (t < 0) continue;
                int col = (int)(t*width/span);
                int v = b.Samples[i];
                bool first = n==0 || i==0 && b.Gap!=0;
                if (first || col != expected[^1].Item1) expected.Add((col,v,v,first));
                else
                {
                    var (_,lo,hi,start) = expected[^1];
                    expected[^1] = (col,Math.Min(lo,v),Math.Max(hi,v),start);
                }
                n++; total+=v; min=Math.Min(min,v); max=Math.Max(max,v);
            }
        }
        Assert.Equal(expected,actual);
        Assert.Equal(new TraceSummary(n,total,min,max),summary);
        var tail = blocks.Skip(blocks.FindLastIndex(b=>b.Gap!=0))
                         .SelectMany(b=>b.Samples).Reverse().ToArray();
        foreach (int length in new[]{1,31,32,33,511,512,513,1717,625000})
            Assert.Equal(tail.Take(length).Average(v=>(double)v),
                         Ch1Scale.RecentMean(blocks.ToArray(),1,length*4));
    }
}
