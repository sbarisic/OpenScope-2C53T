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
