using static System.Buffers.Binary.BinaryPrimitives;
using Xunit;

namespace OpenScope.Streaming;

public class BinaryGroupTests
{
    static byte[] Packet(byte[] body)
    {
        WriteUInt32LittleEndian(body.AsSpan(body.Length-4),Wire.Crc(body.AsSpan(0,body.Length-4)));
        return Wire.Wrap(Wire.Group,body);
    }

    [Fact]
    public void MovingPairsTrackBothEdgesOnlyWhenNegotiated()
    {
        Assert.Equal(Wire.Wrap(Wire.Caps,[2,5]),Wire.Request(Wire.Caps,1,version:2,divisor:2,grouped:true,groupFormats:11));
        Assert.Equal(Wire.Wrap(Wire.Caps,[2,3]),Wire.Request(Wire.Caps,1,version:2,divisor:2,grouped:true,groupFormats:3));
        var body=new byte[16+72];
        body[12]=129;
        body[13]=0x26;
        body.AsSpan(14,64).Fill(255);
        body[14]=0xdf;
        body[15]=0xfd;
        new byte[]{134,5,136,9,0x8f,255}.CopyTo(body,78);
        int received=0;
        void Check(byte[] payload)
        {
            var reader=new FrameReader();
            reader.Feed(Packet(payload),(_,p)=>{
                var t=new Timeline(0);
                Assert.Throws<InvalidDataException>(()=>t.AcceptGroup(p,3));
                var block=Assert.Single(t.AcceptGroup(p,11));
                var expected=Enumerable.Repeat((byte)129,512).ToArray();
                expected[5]=134;
                expected[6]=expected[7]=expected[8]=133;
                expected[9]=128;
                expected[511]=137;
                Assert.Equal(expected,block.Samples);
                received++;
            });
        }
        Check(body);
        foreach (var (index,value) in new[]{ (12,255),(13,32),(13,51),(78,0),(79,0),(81,5),(81,3),(82,0) })
        {
            var malformed=body.ToArray();
            malformed[index]=(byte)value;
            Check(malformed);
        }
        Check(body[..^1]);
        Assert.Equal(1,received);
    }

    [Fact]
    public void MovingPairShortAndLiteralTokensStayInsideAdcRails()
    {
        // Start at zero, step up at 127, then jump to 255 at 256.
        byte[] body=new byte[16+70];
        body[13]=0x24;
        body[14+32]=1;
        new byte[]{127,0,0,255}.CopyTo(body,78);
        int accepted=0;
        void Check()
        {
            new FrameReader().Feed(Packet(body),(_,p)=>{
                var samples=Assert.Single(new Timeline(0).AcceptGroup(p,11)).Samples;
                Assert.Equal(0,samples[126]);
                Assert.Equal(2,samples[127]);
                Assert.Equal(255,samples[256]);
                Assert.Equal(254,samples[511]);
                accepted++;
            });
        }
        Check();
        body[14+15]=128; // moving down at index 127 would wrap
        Check();
        body[14+15]=0;
        body[81]=3; // unnecessary long literal
        Check();
        body[81]=255;
        body[78]=0; // truncated second token
        Check();
        Assert.Equal(1,accepted);
    }

    [Theory]
    [InlineData(0)]
    [InlineData(1)]
    public void SparsePlaneUsesBothFillValuesAndExtendedMoves(int fill)
    {
        Assert.Equal(Wire.Wrap(Wire.Caps,[2,7]),Wire.Request(Wire.Caps,1,version:2,divisor:2,grouped:true,groupFormats:59));
        byte[] body=[..new byte[12],(byte)(100+fill),0x81,(byte)(48+128*fill),..new byte[8],..new byte[24],..new byte[4]];
        for (int j=0;j<16;j++)
        {
            int index=24*(j+1);
            int word=(7+(index>>8) | (index&255)<<4) << ((j&1)*4);
            body[23+j*3/2]|=(byte)word;
            body[24+j*3/2]|=(byte)(word>>8);
        }
        int accepted=0;
        new FrameReader().Feed(Packet(body),(_,p)=>{
            var t=new Timeline(0);
            Assert.Throws<InvalidDataException>(()=>t.AcceptGroup(p,27));
            var block=Assert.Single(t.AcceptGroup(p,59));
            for (int i=0;i<512;i++)
                Assert.Equal(100+fill+(i<384 ? 2*(i/24%2) : 0),block.Samples[i]);
            accepted++;
        });
        Assert.Equal(1,accepted);
    }

    [Fact]
    public void SparseMapRejectsTruncationPaddingAndRedundantLiterals()
    {
        int accepted=0;
        void Check(byte ctrl, byte map, params byte[] payload)
        {
            byte[] body=[..new byte[12],128,0x81,ctrl,map,..new byte[7],..payload,..new byte[4]];
            new FrameReader().Feed(Packet(body),(_,p)=>{
                var samples=Assert.Single(new Timeline(0).AcceptGroup(p,59)).Samples;
                Assert.Equal(128,samples[0]);
                Assert.Equal(130,samples[1]);
                Assert.Equal(130,samples[8]);
                Assert.Equal(129,samples[9]);
                accepted++;
            });
        }
        Check(1,2,2,0);
        Check(1,2,2);
        Check(1,2,0,0);
        Check(1,2,2,0x10);
        Check(1,2,2,0,0);
        Check(0,0);
        Check(65,0,new byte[33]);
        Assert.Equal(1,accepted);
    }

    [Fact]
    public void PackedMovesRequireExactNibbleLengthAndPadding()
    {
        Assert.Equal(Wire.Wrap(Wire.Caps,[2,6]),Wire.Request(Wire.Caps,1,version:2,divisor:2,grouped:true,groupFormats:27));
        int accepted=0;
        void Check(byte length, params byte[] data)
        {
            byte[] body=[..new byte[12],128,(byte)(0x50+length),..new byte[64],..data,..new byte[4]];
            new FrameReader().Feed(Packet(body),(_,p)=>{
                var t=new Timeline(0);
                Assert.Throws<InvalidDataException>(()=>t.AcceptGroup(p,11));
                var samples=Assert.Single(t.AcceptGroup(p,27)).Samples;
                Assert.Equal(128,samples[0]);
                Assert.Equal(130,samples[1]);
                accepted++;
            });
        }
        Check(1,0); // d=1, gap=1
        Check(1,0x10); // nonzero padding
        Check(1,6); // truncated short gap
        Check(2,7); // missing index bits
        Check(3,0x17,0); // gap=1 encoded in three nibbles
        Check(4,15,0); // truncated literal
        Check(5,31,0,8); // unnecessary literal
        Check(37, new byte[19]);
        Assert.Equal(1,accepted);
    }

    [Fact]
    public void PredictorRequiresExactLengthsAndNegotiation()
    {
        Assert.Equal(Wire.Wrap(Wire.Caps,[2,4]),Wire.Request(Wire.Caps,1,version:2,divisor:5,grouped:true));
        Assert.Equal(Wire.Wrap(Wire.Caps,[2,1]),Wire.Request(Wire.Caps,1,version:2,divisor:5));
        Assert.Equal(Wire.Wrap(Wire.Start,[1,0,0,0,0,0,0,5,255,4]),Wire.Request(Wire.Start,1,version:2,divisor:5,codecs:255,grouped:true,groupFormats:4));
        int received=0;
        var body=new byte[16+130];
        body[12]=135;
        body[13]=130;
        void Check(byte[] payload)
        {
            var reader=new FrameReader();
            reader.Feed(Packet(payload),(_,p)=>{
                var t=new Timeline(0);
                Assert.Throws<InvalidDataException>(()=>t.AcceptGroup(p,3));
                var block=Assert.Single(t.AcceptGroup(p,4));
                Assert.All(block.Samples,b=>Assert.Equal(135,b));
                received++;
            });
        }
        Check(body);
        Check(body[..^1]);
        body[13]=131;
        Check([..body,0]);
        body[13]=130;
        body[^5]=0x40; // nonzero padding
        Check(body);
        body[^5]=0;
        body[14]=15; // unnecessary long escape for zero
        Check(body);
        body[14]=0;
        body[4]=32;
        Check([..body[..^4],..body[12..^4],..body[12..]]);
        Assert.Equal(1,received);
    }

    [Fact]
    public void RejectMixedPredictiveAndNarrowBanksBeforePublishing()
    {
        byte[] narrow = [128,0,..new byte[64]];
        byte[] predictive = [127,130,..new byte[128]];
        foreach (bool startsNarrow in new[] {true,false})
        {
            byte[] body=[..new byte[12],..(startsNarrow ? narrow : predictive),
                         ..(startsNarrow ? predictive : narrow),..new byte[4]];
            body[4]=16;
            var reader=new FrameReader();
            int received=0;
            reader.Feed(Packet(body),(_,_)=>received++);
            Assert.Equal(0,received);
            Assert.True(reader.BadFrames>0);
        }
    }

    [Fact]
    public void TernaryAndBinaryBanksShareAGroup()
    {
        byte[] body=[..new byte[12],120,128,1,0,0,0,0,0,0,128,3,128,5,
                     100,0,..new byte[64],..new byte[4]];
        body[4]=16;
        var reader=new FrameReader();
        var timeline=new Timeline(0);
        foreach (var b in Packet(body))
            reader.Feed([b],(_,p)=>{
                Assert.Throws<InvalidDataException>(()=>timeline.AcceptGroup(p,1));
                var blocks=timeline.AcceptGroup(p);
                Assert.Equal(121,blocks[0].Samples[0]);
                Assert.Equal(119,blocks[0].Samples[1]);
                Assert.Equal(121,blocks[0].Samples[511]);
                Assert.All(blocks[0].Samples[2..511],x=>Assert.Equal(120,x));
                Assert.All(blocks[1].Samples,x=>Assert.Equal(100,x));
            });
        Assert.Equal(1024ul,timeline.Next);
        Assert.Equal(0,reader.BadFrames);
    }

    [Fact]
    public void SparseMasksRequireExactlyOneSignPerDeviation()
    {
        int received=0;
        void Check(params byte[] bank)
        {
            var reader=new FrameReader();
            reader.Feed(Packet([..new byte[12],..bank,..new byte[4]]),(_,_)=>received++);
        }
        Check(0,128,0,0,0,0,0,0,0,0);
        Check(255,128,1,0,0,0,0,0,0,0,1,0);
        Check(0,128,1,0,0,0,0,0,0,0,1,1);
        Assert.Equal(3,received);
        Check(0,128,0,0,0,0,0,0,0,1);
        Check(1,128,1,0,0,0,0,0,0,0,0);
        Check(1,128,1,0,0,0,0,0,0,0,2);
        Check(1,128,1,0,0,0,0,0,0,0,2,2);
        Check(0,128,1,0,0,0,0,0,0,0,1,0);
        Check(255,128,1,0,0,0,0,0,0,0,1,1);
        Assert.Equal(3,received);
    }

    [Fact]
    public void AdjacentBanksKeepAbsoluteIndicesAndIsolatedGaps()
    {
        for (int count=1;count<=6;count++)
        {
            var p=new byte[16+84*count];
            WriteUInt32LittleEndian(p,123);
            WriteUInt64LittleEndian(p.AsSpan(4),1024UL+1+((ulong)(count-1)<<4));
            for (int i=0;i<count;i++)
            {
                var bank=p.AsSpan(12+i*84,84);
                bank[0]=(byte)(128+i);
                bank[1]=9;
                bank.Slice(2,64).Fill(0xaa);
                for (int j=0;j<9;j++)
                {
                    int x=j==8 ? 511 : j*55;
                    bank[66+2*j]=(byte)x;
                    bank[67+2*j]=(byte)(20+(x>>8));
                }
            }
            var wire=Packet(p);
            var timeline=new Timeline(123);
            var reader=new FrameReader();
            int received=0;
            foreach (var chunk in wire.Chunk(13))
                reader.Feed(chunk,(cmd,body)=>{
                    Assert.Equal(Wire.Group,cmd);
                    Assert.Empty(new Timeline(122).AcceptGroup(body));
                    var blocks=timeline.AcceptGroup(body);
                    Assert.Equal(count,blocks.Length);
                    foreach(var b in blocks)
                    {
                        Assert.Equal(received==0 ? 1024ul : 0ul,b.Gap);
                        Assert.Equal((ulong)(1024+received*512),b.First);
                        for (int j=0;j<512;j++)
                        {
                            int code=j==511 || j%55==0 && j<440 ? 20+j%2 : 128+received+((j^received)&1);
                            Assert.Equal(code,b.Samples[j]);
                        }
                        received++;
                    }
                    Assert.Empty(timeline.AcceptGroup(body));
                });
            Assert.Equal(count,received);
            Assert.Equal(0,reader.BadFrames);
            Assert.Equal(1024ul,timeline.Lost);
        }
    }

    [Fact]
    public void CorruptGroupCannotReleaseAPartialCapture()
    {
        var p=new byte[16+66+70];
        p[4]=16;
        p[79]=2;
        p[146]=2;
        var reader=new FrameReader();
        int received=0;
        void Check(byte[] payload) => reader.Feed(Packet(payload),(_,_)=>received++);
        Check(p);
        Assert.Equal(1,received);
        Check(p[..^1]);
        Check([..p,0]);
        p[146]=0; // duplicate index
        Check(p);
        p[79]=10;
        Check(p);
        p[79]=2;
        p[4]=96;
        Check(p);
        Assert.Equal(1,received);
        Assert.True(reader.BadFrames>=5);
    }
}
