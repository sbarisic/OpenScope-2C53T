using static System.Buffers.Binary.BinaryPrimitives;
using Xunit;

namespace OpenScope.Streaming;

public class NativeRateTests
{
    [Fact]
    public void ReadFirmwareVectorsAcrossPacketBoundaries()
    {
        var path = Path.Combine(AppContext.BaseDirectory, "stream_compact.hex");
        byte[] wire = File.ReadAllLines(path).SelectMany(line => Convert.FromHexString(line)).ToArray();
        foreach (int chunk in new[] { 1, 63, 64, 65, wire.Length })
        {
            var timeline = new Timeline(123);
            var reader = new FrameReader();
            int received = 0;
            foreach (var packet in wire.Chunk(chunk))
                reader.Feed(packet, (cmd, p) =>
                {
                    if (cmd==Wire.Group)
                    {
                        if (received==12)
                        {
                            Assert.Throws<InvalidDataException>(()=>timeline.AcceptGroup(p,27));
                            var sparse=timeline.AcceptGroup(p,59);
                            Assert.Equal(2,sparse.Length);
                            for (int j=0;j<2;j++)
                                for (int i=0;i<512;i++)
                                    Assert.Equal(100+j+(i<384 ? i/24%2*2 : 0)+(i is 1 or 511 ? 1 : 0),
                                                 sparse[j].Samples[i]);
                            received+=sparse.Length;
                            return;
                        }
                        if (received==11)
                        {
                            Assert.Throws<InvalidDataException>(()=>timeline.AcceptGroup(p,11));
                            var moving=Assert.Single(timeline.AcceptGroup(p,27));
                            for (int i=0;i<512;i++)
                            {
                                int sample=i==69 ? 128 : i==70 ? 127 : i==344 ? 60 :
                                    (i<256 ? 129 : 133)+(i&1);
                                Assert.Equal(sample,moving.Samples[i]);
                            }
                            received++;
                            return;
                        }
                        if (received==10)
                        {
                            var moving=Assert.Single(timeline.AcceptGroup(p,11));
                            for (int i=0;i<512;i++)
                            {
                                int sample=i==47 ? 127 : i==511 ? 255 :
                                    (i<256 ? 128 : i<384 ? 135 : 0)+(i&1);
                                Assert.Equal(sample,moving.Samples[i]);
                            }
                            received++;
                            return;
                        }
                        if (received==8)
                        {
                            var pair=timeline.AcceptGroup(p,4);
                            Assert.Equal(2,pair.Length);
                            for (int j=0;j<2;j++)
                                for (int k=0;k<512;k++)
                                {
                                    int i=k/4;
                                    int value=i%23==0 ? i*43 : (j==1 ? 251 : 2)+(i&1)*2;
                                    Assert.Equal(unchecked((byte)value),pair[j].Samples[k]);
                                }
                            received+=2;
                            return;
                        }
                        Assert.Equal(6,received);
                        var banks=timeline.AcceptGroup(p);
                        Assert.Equal(2,banks.Length);
                        for (int i=0;i<512;i++)
                        {
                            Assert.Equal(i%17==0 ? 120+2*(i/17%2) : 121,banks[0].Samples[i]);
                            Assert.Equal(i is 15 or 511 ? 218 : 117+i%2,banks[1].Samples[i]);
                        }
                        received+=banks.Length;
                        return;
                    }
                    Assert.Equal(Wire.Compact, cmd);
                    var block = timeline.Accept(p, true);
                    Assert.NotNull(block);
                    Assert.Equal((ulong)received*512, block.First);
                    Assert.Equal(512, block.Samples.Length);
                    for (int i=0; i<512; i++)
                    {
                        int code = received switch
                        {
                            0 => 90+(i/49%4),
                            1 => 90+(i/49%4)*5,
                            2 => -(i/33%2),
                            3 => 15+i*5,
                            4 => i%17*53+(i%61==0 ? 1 : 0),
                            _ => 255+(i%10==1 ? 1 : 0)+((i%10) switch
                            {
                                3 => i/10%2==0 ? 2 : 4,
                                5 => i/10%2==0 ? 3 : 45,
                                _ => 0
                            })
                        };
                        Assert.Equal(unchecked((byte)code), block.Samples[i]);
                    }
                    received++;
                });
            Assert.Equal(14, received);
            Assert.Equal(7168ul,timeline.Next);
        }
    }

    [Fact]
    public void DeltaRequiresExactBitsAndFirstLiteral()
    {
        var path = Path.Combine(AppContext.BaseDirectory, "stream_compact.hex");
        byte[] frame = Convert.FromHexString(File.ReadAllLines(path)[5]);
        byte[] payload = frame[4..^1];
        bool Valid(byte[] p)
        {
            WriteUInt32LittleEndian(p.AsSpan(p.Length-4),Wire.Crc(p.AsSpan(0,p.Length-4)));
            return Wire.ValidData(p,true);
        }
        Assert.True(Valid(payload));
        for (int n=16;n<payload.Length;n++) Assert.False(Valid(payload[..n]));
        Assert.False(Valid([..payload,0]));
        payload[4]^=8;
        Assert.False(Valid(payload));
        payload[4]^=8;
        payload[5]|=1;
        Assert.False(Valid(payload));
        payload[5]&=254;
        payload[12]&=254;
        Assert.False(Valid(payload));
    }

    [Fact]
    public void PeriodBlocksAreIndependent()
    {
        var random = new Random(251);
        for (int lag = 1; lag <= 128; lag++)
        {
            int prefix = (lag+7)&~7, groups = (512-prefix)/8;
            var p = new byte[528];
            WriteUInt32LittleEndian(p,1);
            p[4] = 0x78;
            p[12] = (byte)lag;
            random.NextBytes(p.AsSpan(13,prefix));
            byte[] expected = new byte[512];
            p.AsSpan(13,prefix).CopyTo(expected);
            int i = prefix, next = 13+prefix+(groups+1)/2;
            for (int g=0;g<groups;g++)
            {
                int bits = lag == 1 ? 0 : (lag+g)%9;
                p[13+prefix+g/2] |= (byte)(bits<<((g&1)*4));
                for (int j=0;j<8;j++,i++)
                {
                    int delta = bits == 0 ? 0 : random.Next(-(1<<(bits-1)),1<<(bits-1));
                    expected[i] = unchecked((byte)(expected[i-lag]+delta));
                    int zig = delta<0 ? -1-2*delta : 2*delta;
                    for (int k=0;k<bits;k++)
                    {
                        int bit = j*bits+k;
                        p[next+bit/8] |= (byte)(((zig>>k)&1)<<(bit%8));
                    }
                }
                next += bits;
            }
            Array.Resize(ref p,next+4);
            bool Valid()
            {
                WriteUInt32LittleEndian(p.AsSpan(p.Length-4), Wire.Crc(p.AsSpan(0,p.Length-4)));
                return Wire.ValidData(p,true);
            }
            Assert.True(Valid());
            var reader = new FrameReader();
            int received = 0;
            foreach (var b in Wire.Wrap(Wire.Compact,p).Chunk(31))
                reader.Feed(b, (_,data) => { Assert.Equal(expected,Wire.Decode(data,true)); received++; });
            Assert.Equal(1,received);
            Assert.Equal(0,reader.BadFrames);
            p[12]=0; Assert.False(Valid());
            p[12]=129; Assert.False(Valid());
            p[12]=(byte)lag;
            if ((groups&1)!=0)
            {
                p[13+prefix+groups/2] |= 0x10;
                Assert.False(Valid());
                p[13+prefix+groups/2] &= 15;
            }
            p[13+prefix]=9; Assert.False(Valid());
            p[13+prefix]=0x9f; Assert.False(Valid());
        }
    }

    [Theory]
    [InlineData(0)]
    [InlineData(1)]
    [InlineData(2)]
    [InlineData(3)]
    [InlineData(6)]
    public void SparseMaskRoundTrip(int predictor)
    {
        bool paired = predictor is 1 or 2;
        int n = paired ? 16 : 8;
        var p = new byte[16+n+2];
        WriteUInt32LittleEndian(p,77);
        p[4]=(byte)(0x88 | predictor<<4);
        p[12]=1;
        p[12+n]=paired ? (byte)3 : (byte)254;
        p[13+n]=123;
        bool Valid()
        {
            WriteUInt32LittleEndian(p.AsSpan(p.Length-4),Wire.Crc(p.AsSpan(0,p.Length-4)));
            return Wire.ValidData(p,true);
        }
        Assert.True(Valid());
        var reader=new FrameReader();
        var timeline=new Timeline(77);
        foreach (byte value in Wire.Wrap(Wire.Compact,p))
            reader.Feed([value], (_,body)=>{
                var b=timeline.Accept(body,true)!;
                Assert.Equal(512,b.Samples.Length);
                Assert.All(b.Samples, x=>Assert.Equal(123,x));
            });
        Assert.Equal(512UL,timeline.Next);
        Assert.Equal(0,reader.BadFrames);
        p[12]=0; Assert.False(Valid());
        p[12]=255; Assert.False(Valid());
        p[12]=1; p[12+n]=paired ? (byte)0 : (byte)255; Assert.False(Valid());
        p[4]=0xf8; Assert.False(Valid());
    }

    [Fact]
    public void ExtendedCapsAndRunPattern()
    {
        Assert.Equal(Wire.Wrap(Wire.Caps, [2,2]), Wire.Request(Wire.Caps,0,version:2,divisor:2));
        Assert.Equal(Wire.Wrap(Wire.Caps, [2,1]), Wire.Request(Wire.Caps,0,version:2,divisor:5));
        Assert.Equal(Wire.Wrap(Wire.Caps, [2]), Wire.Request(Wire.Caps,0,version:2,divisor:12));
        var reader = new FrameReader();
        var caps = new byte[66];
        caps[0]=2; caps[13]=48; caps[61]=3;
        int seen=0;
        foreach (byte value in Wire.Wrap(Wire.Capabilities,caps))
            reader.Feed([value], (_,p) => { Assert.Equal(caps,p); seen++; });
        Assert.Equal(1,seen);
        byte[] samples = Enumerable.Range(0,512).Select(i=>(byte)((i>>3)^190)).ToArray();
        Block b = new(190*512, samples, 0, 4);
        Assert.True(Wire.PatternMatches(b,4));
        Assert.False(Wire.PatternMatches(b));
        samples[511]^=1;
        Assert.False(Wire.PatternMatches(b,4));
    }

    [Theory]
    [InlineData(1)]
    [InlineData(447)]
    [InlineData(448)]
    [InlineData(512)]
    public void CompactTimelineAndIntegrity(int literals)
    {
        const ulong first = (1UL << 44) + 512;
        var normal=Packet(literals);
        var p=new byte[normal.Length-12];
        WriteUInt32LittleEndian(p,77);
        WriteUInt64LittleEndian(p.AsSpan(4),first | normal[1] | 3UL);
        normal.AsSpan(24).CopyTo(p.AsSpan(12));
        WriteUInt32LittleEndian(p.AsSpan(p.Length-4),Wire.Crc(p.AsSpan(0,p.Length-4)));
        var t=new Timeline(77);
        var reader=new FrameReader();
        var wire=Wire.Wrap(Wire.Compact,p);
        int seen=0;
        foreach(byte b in wire)
            reader.Feed([b], (cmd,body) => {
                Assert.Equal(Wire.Compact,cmd);
                var block=t.Accept(body,true)!;
                Assert.Equal(first,block.First);
                Assert.Equal(first,block.Gap);
                Assert.Equal(Wire.Decode(normal),block.Samples);
                Assert.Equal(normal[1]|3,block.Flags);
                seen++;
            });
        Assert.Equal(1,seen);
        Assert.Null(t.Accept(p,true));
        Assert.Null(new Timeline(78).Accept(p,true));
        p[5]|=1;
        Assert.False(Wire.ValidData(p,true));
        WriteUInt32LittleEndian(p.AsSpan(p.Length-4),Wire.Crc(p.AsSpan(0,p.Length-4)));
        Assert.False(Wire.ValidData(p,true));
    }

    [Theory]
    [InlineData(1,1)]
    [InlineData(1,383)]
    [InlineData(2,1)]
    [InlineData(2,129)]
    [InlineData(2,383)]
    public void PredictorIsSelfContained(int prediction, int literals)
    {
        byte[] p = new byte[16 + 128 + literals], raw = new byte[512];
        WriteUInt32LittleEndian(p,1);
        p[4]=(byte)(8 | prediction << 4);
        int next=140;
        for (int i=0;i<512;i++)
        {
            int code = i<literals ? 3 : (i*37 + i/7)%3;
            p[12+i/4] |= (byte)(code << ((i%4)*2));
            if (code==3) p[next++]=raw[i]=(byte)(251-i*67);
            else
            {
                int expected = prediction==1 || i==1 ? raw[i-1] : 2*raw[i-1] - raw[i-2];
                raw[i] = unchecked((byte)(expected + new[]{0,1,-1}[code]));
            }
        }
        WriteUInt32LittleEndian(p.AsSpan(p.Length-4),Wire.Crc(p.AsSpan(0,p.Length-4)));
        Assert.True(Wire.ValidData(p,true));
        Assert.Equal(raw,Wire.Decode(p,true));
        p[12]&=0xfc;
        WriteUInt32LittleEndian(p.AsSpan(p.Length-4),Wire.Crc(p.AsSpan(0,p.Length-4)));
        Assert.False(Wire.ValidData(p,true));
    }

    [Theory]
    [InlineData(1)]
    [InlineData(2)]
    [InlineData(32)]
    [InlineData(447)]
    public void ExactSlopeRestartsEveryBlock(int literals)
    {
        byte[] p = new byte[16 + 64 + literals], raw = new byte[512];
        p[4]=0x38;
        for (int i=0;i<512;i++)
        {
            if (i<literals) p[76+i]=raw[i]=(byte)(244+i*13);
            else
            {
                p[12+i/8] |= (byte)(1 << (i%8));
                raw[i] = unchecked((byte)(244+(literals==1 ? 0 : i*13)));
            }
        }
        WriteUInt32LittleEndian(p.AsSpan(p.Length-4),Wire.Crc(p.AsSpan(0,p.Length-4)));
        Assert.True(Wire.ValidData(p,true));
        Assert.Equal(raw,Wire.Decode(p,true));
        p[12]|=1;
        WriteUInt32LittleEndian(p.AsSpan(p.Length-4),Wire.Crc(p.AsSpan(0,p.Length-4)));
        Assert.False(Wire.ValidData(p,true));
    }

    [Theory]
    [InlineData(4,3)]
    [InlineData(4,99)]
    [InlineData(4,447)]
    [InlineData(5,5)]
    [InlineData(5,447)]
    [InlineData(6,1)]
    [InlineData(6,7)]
    [InlineData(6,505)]
    public void RepackedStream(int mode, int literals)
    {
        int bits = mode == 6 ? 1 : mode == 4 ? 2 : 4;
        int used = mode == 6 ? literals-1 : literals*bits;
        byte[] p = new byte[16 + 65 + (used+7)/8], expected = new byte[512];
        WriteUInt32LittleEndian(p,1);
        p[4]=(byte)(8 | mode<<4);
        int value = p[76] = (byte)(mode==6 ? 255 : 128);
        int bit=0;
        for (int i=0; i<512; i++)
        {
            if (i>=literals) p[12+i/8] |= (byte)(1<<(i%8));
            else if (i>0 || mode!=6)
            {
                int code = (i*13+1) & ((1<<bits)-1);
                p[77+bit/8] |= (byte)(code<<(bit%8));
                bit+=bits;
                value=mode==6 ? value+(code==0 ? 1 : -1) : 128+code;
            }
            expected[i]=unchecked((byte)value);
        }
        void Seal() => WriteUInt32LittleEndian(p.AsSpan(p.Length-4),Wire.Crc(p.AsSpan(0,p.Length-4)));
        Seal();
        Assert.True(Wire.ValidData(p,true));
        Assert.Equal(expected,Wire.Decode(p,true));
        if (used%8!=0)
        {
            p[^5]|=128;
            Seal();
            Assert.False(Wire.ValidData(p,true));
            p[^5]&=127;
        }
        p[4]=120;
        Seal();
        Assert.False(Wire.ValidData(p,true));
    }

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
    [InlineData(5)]
    [InlineData(4)]
    [InlineData(3)]
    [InlineData(12)]
    [InlineData(2)]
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
