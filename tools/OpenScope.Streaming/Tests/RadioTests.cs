using Xunit;

namespace OpenScope.Streaming;

public class RadioTests
{
    static byte[] Modulate(AudioMode mode, double rate, double carrier, double tone=1000, double interferer=0)
    {
        var values=new byte[(int)(rate*.15)];
        for (int i=0;i<values.Length;i++)
        {
            double t=Math.Tau*i/rate;
            double amplitude=mode==AudioMode.AM ? 55+28*Math.Cos(t*tone) : 55;
            double angle=carrier*t+(mode==AudioMode.NarrowFM ? 2300/tone*Math.Sin(t*tone) : 0);
            values[i]=(byte)Math.Round(118+amplitude*Math.Cos(angle)+interferer*Math.Sin(t*(carrier-23000)));
        }
        return values;
    }

    static float[] Output(AudioMode mode, double rate, double carrier, byte[] input, int chunk)
    {
        var monitor=new AudioMonitor(rate,new(mode,carrier));
        for (int pos=0;pos<input.Length;pos+=chunk)
            monitor.Add(new((ulong)pos,input[pos..Math.Min(pos+chunk,input.Length)],0,0));
        float[] audio=new float[4800];
        monitor.Read(audio,1);
        Assert.Equal(0,monitor.Underruns);
        Assert.Equal(audio.Length,monitor.Played);
        return audio;
    }

    static double Tone(float[] data, double hz)
    {
        double i=0,q=0;
        for (int n=480;n<data.Length;n++)
        {
            double t=hz*n*Math.Tau/48000;
            i+=Math.Cos(t)*data[n];
            q+=Math.Sin(t)*data[n];
        }
        return 2*Math.Sqrt(i*i+q*q)/(data.Length-480);
    }

    [Theory]
    [InlineData(AudioMode.AM,50,100000)]
    [InlineData(AudioMode.NarrowFM,50,100000)]
    [InlineData(AudioMode.AM,12,100000)]
    [InlineData(AudioMode.NarrowFM,12,450000)]
    [InlineData(AudioMode.AM,3,1500000)]
    [InlineData(AudioMode.NarrowFM,2,3000000)]
    public void RecoversModulationWithInterferenceAndUnalignedBlocks(AudioMode mode,int divisor,double carrier)
    {
        double rate=(double)Wire.Clock/divisor;
        var samples=Modulate(mode,rate,carrier,1000,30);
        var audio=Output(mode,rate,carrier,samples,512);
        Assert.InRange(Tone(audio,1000),.17,.26);
        Assert.InRange(Tone(audio,2000),0,.005);
        Assert.InRange(Tone(audio,23000),0,.002);
        Assert.Equal(audio,Output(mode,rate,carrier,samples,731));
    }

    [Theory]
    [InlineData(AudioMode.AM)]
    [InlineData(AudioMode.NarrowFM)]
    public void ReprimesAfterLossAndSilencesMissingCarrier(AudioMode mode)
    {
        var audio=new AudioMonitor(250000,new(mode,100000));
        var input=Modulate(mode,250000,100000);
        audio.Add(new(0,input,0,0));
        float[] output=new float[480];
        audio.Read(output,1);
        Assert.True(output.Any(x=>Math.Abs(x)>.1));
        audio.Add(new((ulong)input.Length+1,new byte[512],1,0));
        audio.Read(output,1);
        Assert.All(output,x=>Assert.Equal(0,x));
        audio.Add(new((ulong)input.Length+513,new byte[40000],0,0));
        float[] silence=new float[4800];
        audio.Read(silence,1);
        Assert.All(silence.Skip(2400),x=>Assert.InRange(x,-.001f,.001f));
    }

    [Fact]
    public void StartingOnAnOffsetCarrierDoesNotCreateAnFmPulse()
    {
        var samples=Modulate(AudioMode.Direct,250000,99000);
        var audio=Output(AudioMode.NarrowFM,250000,100000,samples,512);
        Assert.InRange(audio.Max(x=>Math.Abs(x)),0,.015);
    }

    [Theory]
    [InlineData(AudioMode.AM)]
    [InlineData(AudioMode.NarrowFM)]
    public void RetuningFlushesOldAudioButKeepsTheEndpointAndRawClock(AudioMode mode)
    {
        const double rate=250000;
        var start=new RadioTuning(mode,100000);
        var audio=new AudioMonitor(rate,start);
        var link=new Link(null!,4,0,0) { Tuning=start, Monitor=audio, Running=true };
        byte[] old=Modulate(mode,rate,100000);
        audio.Add(new(0,old,0,0));
        int buffered=audio.Buffered;
        Assert.False(link.TryTune(113001));
        Assert.False(link.TryTune(double.NaN));
        Assert.True(link.TryTune(100000));
        Assert.Equal(start,link.Tuning);
        Assert.Equal(buffered,audio.Buffered);
        Assert.True(link.TryTune(61000));
        Assert.Same(audio,link.Monitor);
        Assert.Equal(61000,link.Tuning.CarrierHz);
        Assert.Equal(rate,link.Rate);
        float[] output=new float[4800];
        audio.Read(output,1);
        Assert.All(output,x=>Assert.Equal(0,x));
        byte[] next=Modulate(mode,rate,61000,1500);
        audio.Add(new((ulong)old.Length,next,0,0));
        audio.Read(output,1);
        Assert.InRange(Tone(output,1500),.17,.26);
        Assert.InRange(Tone(output,1000),0,.005);
        Assert.Equal(0,audio.Underruns+audio.Overruns);
    }

    [Fact]
    public void GuardRetunesDuringReconnectAndAutoRateChanges()
    {
        var link=new Link(null!,4,0,0,2) { Tuning=new(AudioMode.AM,100000) };
        Assert.False(link.TryTune(102000));
        link.Running=true;
        link.AutoDivisor=_=>2;
        Assert.False(link.TryTune(114000));
        Assert.True(link.TryTune(113000));
        link.AutoDivisor=null;
        Assert.True(link.TryTune(3000000));
        Assert.Equal(3000000,link.Tuning.CarrierHz);
        Assert.False(new Link(null!,4,0,0) { Running=true }.TryTune(98000));
    }

    [Fact]
    public void RefuseAliasesAndInvalidTuning()
    {
        foreach (double hz in new[]{double.NaN,double.PositiveInfinity,-1,0,11999,113001,125000,250000})
            Assert.Throws<ArgumentOutOfRangeException>(()=>new AudioMonitor(250000,new(AudioMode.AM,hz)));
        Assert.True(new RadioTuning(AudioMode.AM,113000).ValidFor(250000));
    }
}
