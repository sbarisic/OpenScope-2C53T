using static System.Buffers.Binary.BinaryPrimitives;
using Xunit;

namespace OpenScope.Streaming;

public class NativeRateTests
{
    static byte[] Packet(int literals)
    {
        int n = literals >= 448 ? 512 : 64 + literals;
        byte[] p = new byte[28 + n];
        p[0] = 2;
        p[1] = (byte)(n == 512 ? 0 : 8);
        WriteUInt16LittleEndian(p.AsSpan(2),512);
        WriteUInt32LittleEndian(p.AsSpan(4),77);
        WriteUInt32LittleEndian(p.AsSpan(20),77);
        for (int i=0; i<512; i++)
        {
            if (n == 512) p[24+i] = (byte)Math.Min(i,literals-1);
            else if (i<literals) p[88+i] = (byte)i;
            else p[24 + i/8] |= (byte)(1 << (i%8));
        }
        WriteUInt32LittleEndian(p.AsSpan(p.Length-4),Wire.Crc(p.AsSpan(0,p.Length-4)));
        return p;
    }

    [Fact]
    public void StatsUseFirmwareOpcodeAndExactSize()
    {
        Assert.Equal(0x35,Wire.Request(Wire.Stats,77)[1]);
        var reader = new FrameReader();
        int received = 0;
        reader.Feed(Wire.Wrap(0xa4,new byte[44]),(cmd,p) => {
            Assert.Equal(Wire.Counters,cmd);
            Assert.Equal(44,p.Length);
            received++;
        });
        Assert.Equal(1,received);
        Assert.Equal(0,reader.BadFrames);
    }

    [Theory]
    [InlineData(1)]
    [InlineData(447)]
    [InlineData(448)]
    [InlineData(512)]
    public void FramesSurviveFragmentation(int literals)
    {
        byte[] packet = Wire.Wrap(Wire.Data,Packet(literals));
        var reader = new FrameReader();
        var timeline = new Timeline(77);
        int received = 0;
        foreach (byte b in packet) reader.Feed([b],(_,p) => {
            var block = timeline.Accept(p)!;
            for (int i=0; i<512; i++) Assert.Equal((byte)Math.Min(i,literals-1),block.Samples[i]);
            received++;
        });
        Assert.Equal(1,received);
        Assert.Equal(512UL,timeline.Next);
        Assert.Equal(0,reader.BadFrames);
    }

    [Fact]
    public void RejectsMalformedEvenWithValidChecksum()
    {
        foreach (int index in new[] {1,2,24,30}) {
            var p = Packet(7);
            p[index] ^= (byte)(index==1 ? 128 : 1);
            WriteUInt32LittleEndian(p.AsSpan(p.Length-4),Wire.Crc(p.AsSpan(0,p.Length-4)));
            Assert.False(Wire.ValidData(p));
        }
        Assert.Equal(0xcbf43926u,Wire.Crc("123456789"u8));
    }

    [Fact]
    public void AutoRequiresMatchingMachineFirmwareAndWorkload()
    {
        Qualification[] profiles = [new("pc",1,Workload.Disk,13), new("pc",1,Workload.Plot,16),
            new("pc",1,Workload.Combined,25)];
        Assert.Equal(25,Qualification.Choose(profiles,"pc",1,Workload.Combined));
        Assert.Equal(13,Qualification.Choose(profiles,"pc",1,Workload.Disk));
        Assert.Equal(50,Qualification.Choose(profiles,"pc",2,Workload.Disk));
        Assert.Equal(50,Qualification.Choose(profiles,"other",1,Workload.Disk));
        Assert.Equal(50,Qualification.Choose(profiles[..2],"pc",1,Workload.Plot|Workload.Disk));
    }

    [Theory]
    [InlineData(25)]
    [InlineData(13)]
    [InlineData(12)]
    public async Task NativeFileAndPlayback(byte divisor)
    {
        string stem=Path.Combine(Path.GetTempPath(),Guid.NewGuid().ToString());
        var writer = new Recorder(stem,77,8,false,1,0,null,divisor,2);
        double rate=(double)Wire.Clock/divisor;
        var audio=new AudioMonitor(rate);
        try {
            for (int i=0;i<rate*0.15/512;i++)
            {
                var samples=Enumerable.Range(0,512).Select(x=>(byte)(x ^ i ^ (x>>8))).ToArray();
                var block=new Block((ulong)i*512,samples,0,4);
                writer.Add(block);
                audio.Add(block);
            }
            ulong count=(ulong)Math.Ceiling(rate*0.15/512)*512;
            await writer.Finish("Stopped",count);
            Assert.Equal((long)count,Qualification.Verify(stem,77,divisor,1));
            audio.Read(new float[480],1);
            Assert.Equal(480,audio.Played);
            Assert.Equal(0,audio.Underruns);
            Assert.InRange(audio.Buffered,rate*0.13,rate*0.15);
        } finally {
            File.Delete(stem+".u8");
            File.Delete(stem+".jsonl");
        }
    }
}
