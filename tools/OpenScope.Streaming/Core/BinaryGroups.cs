using System.Numerics;
using static System.Buffers.Binary.BinaryPrimitives;

namespace OpenScope.Streaming;

// A6 carries 1..6 adjacent blocks in a single CRC domain. Validate every
// index before releasing even the first block to audio or disk.
internal static class BinaryGroups
{
    internal static bool Valid(ReadOnlySpan<byte> p)
    {
        if (p.Length is <26 or >520 || (p[4]&0x0c)!=0 || (p[5]&1)!=0 ||
            (p[4]>>4)>5 || Wire.Crc(p[..^4])!=ReadUInt32LittleEndian(p[^4..])) return false;
        int offset=12;
        for (int i=0;i<=(p[4]>>4);i++)
        {
            if (offset+10>p.Length-4) return false;
            // A session negotiates either predictive or narrow banks.
            if ((p[offset+1]>=130)!=(p[13]>=130)) return false;
            if (p[offset+1]>=130)
            {
                int n=p[offset+1];
                if (p[4]>=32 || n>252 || offset+n>p.Length-4 ||
                    !Predict(p.Slice(offset,n),default)) return false;
                offset+=n;
                continue;
            }
            if (p[offset+1]==0x81)
            {
                int n=Sparse(p[offset..^4],default);
                if (n==0) return false;
                offset+=n;
                continue;
            }
            if (p[offset+1]==0x80)
            {
                ulong map=ReadUInt64LittleEndian(p[(offset+2)..]);
                int masks=BitOperations.PopCount(map), signs=offset+10+masks, changes=0;
                if (signs>p.Length-4) return false;
                foreach (byte mask in p[(offset+10)..signs])
                {
                    if (mask==0) return false;
                    changes+=BitOperations.PopCount(mask);
                }
                int end=signs+(changes+7)/8;
                if (changes>128 || end-offset>84 || end>p.Length-4 ||
                    ((changes&7)!=0 && (p[end-1]>>(changes&7))!=0)) return false;
                // At the ADC rails one sign would wrap around.
                if (p[offset] is 0 or 255)
                    for (int bit=0;bit<changes;bit++)
                        if (((p[signs+bit/8]>>(bit&7))&1)==(p[offset]&1)) return false;
                offset=end;
                continue;
            }
            int extra=p[offset+1];
            if (extra is >=0x21 and <=0x32 or >=0x51 and <=0x74)
            {
                int length=MovingLength(extra);
                if (offset+length>p.Length-4 || !Moving(p.Slice(offset,length),default)) return false;
                offset+=length;
                continue;
            }
            int next=offset+66+2*extra;
            if (extra>9 || next>p.Length-4) return false;
            int previous=-1;
            for (int j=offset+66;j<next;j+=2)
            {
                int index=p[j]+((p[j+1]&1)<<8);
                if (index<=previous) return false;
                previous=index;
            }
            offset=next;
        }
        return offset==p.Length-4;
    }

    // Flag 4. Each bank starts with the first raw value and total length.
    // Validate before allocating any output. Residuals are independent of
    // predictor state, so the first pass only needs to count codewords.
    static bool Predict(ReadOnlySpan<byte> bank, Span<byte> samples)
    {
        if (!samples.IsEmpty) samples[0]=bank[0];
        int pos=2, word=0, bits=0;
        for (int i=1;i<Wire.Samples;i++)
        {
            while (bits<14 && pos<bank.Length)
            {
                word|=bank[pos++]<<bits;
                bits+=8;
            }
            int error, used;
            if ((word&3)!=3) { used=2; error=(word&3)==2 ? -1 : word&1; }
            else if ((word&4)==0) { used=4; error=(word&8)==0 ? 2 : -2; }
            else if ((word&8)==0) { used=5; error=(word&16)==0 ? 3 : -3; }
            else if ((word&48)==0)
            {
                used=14;
                error=(sbyte)(word>>6);
                if (error is >=-12 and <=12) return false;
            }
            else
            {
                if ((word&48)==16) { used=7; error=4; }
                else if ((word&48)==32) { used=8; error=5+((word>>6)&1); }
                else if ((word&64)==0) { used=9; error=7+((word>>7)&1); }
                else { used=10; error=9+((word>>7)&3); }
                if ((word&(1<<(used-1)))!=0) error=-error;
            }
            if (used>bits) return false;
            word>>=used;
            bits-=used;
            if (!samples.IsEmpty)
            {
                int estimate=i<5 ? samples[i-1] :
                    (5*samples[i-1]+2*samples[i-2]+3*samples[i-3]-samples[i-4]-samples[i-5]+4)>>3;
                samples[i]=unchecked((byte)(estimate+error));
            }
        }
        return pos==bank.Length && bits<8 && word==0;
    }

    // Sparse banks omit repeated parity bytes. Rebuild a bounded plane
    // and reuse the packed-move rules, including rail and padding checks.
    static int Sparse(ReadOnlySpan<byte> bank, Span<byte> output)
    {
        if (bank.Length<11) return 0;
        int nibbles=bank[2]&127;
        if (nibbles is 0 or >64) return 0;
        byte fill=(byte)((bank[2]&128)==0 ? 0 : 255);
        ulong map=ReadUInt64LittleEndian(bank[3..]);
        int literals=BitOperations.PopCount(map), bytes=(nibbles+1)/2;
        int length=11+literals+bytes;
        if (literals>=55 || length>84 || length>bank.Length) return 0;
        Span<byte> full=stackalloc byte[66+32];
        full[0]=bank[0];
        full[1]=(byte)(0x50+nibbles);
        full.Slice(2,64).Fill(fill);
        int pos=11;
        while (map!=0)
        {
            byte value=bank[pos++];
            if (value==fill) return 0;
            full[2+BitOperations.TrailingZeroCount(map)]=value;
            map&=map-1;
        }
        bank.Slice(pos,bytes).CopyTo(full[66..]);
        return Moving(full[..(66+bytes)],output) ? length : 0;
    }

    static int MovingLength(int tag) => 66+(tag>=0x51 ? (tag-0x50+1)/2 : tag-0x20);

    // Validate without allocating. On the second pass emit runs up to
    // each change. The two possible new edge codes have opposite parity.
    static bool Moving(ReadOnlySpan<byte> bank, Span<byte> output)
    {
        int basis=bank[0], previous=0;
        if (basis==255) return false;
        bool packed=bank[1]>=0x51;
        int pos=66, end=packed ? 66+bank[1]-0x50 : bank.Length;
        if (packed && (end&1)!=0 && (bank[^1]&0xf0)!=0) return false;
        while (pos<end)
        {
            int token, index, distance=1, upper=0;
            if (packed)
            {
                int start=66+(pos-66)/2;
                int word=bank[start];
                if (start+1<bank.Length) word|=bank[start+1]<<8;
                if (start+2<bank.Length) word|=bank[start+2]<<16;
                word>>=(pos&1)*4;
                int prefix=word&15;
                pos+=prefix<6 ? 1 : prefix==6 ? 2 : prefix<15 ? 3 : 5;
                if (pos>end) return false;
                token=prefix==15 ? 0 : 1;
                if (prefix<4) index=previous+prefix+1;
                else if (prefix<6) { index=previous+1; distance=prefix-2; }
                else if (prefix==6) index=previous+5+((word>>4)&15);
                else if (prefix<15)
                {
                    index=((prefix-7)&1)*256+((word>>4)&255);
                    distance=1+(prefix-7)/2;
                    if ((distance==1 && index-previous<=20) ||
                        (distance<=3 && index-previous==1)) return false;
                }
                else
                {
                    index=(word>>4)&511;
                    upper=(word>>12)&254;
                }
            }
            else if ((token=bank[pos++])==0)
            {
                if (pos+2>bank.Length) return false;
                index=bank[pos++] | ((bank[pos]&1)<<8);
                upper=bank[pos++]&254;
            }
            else if (token>=128)
            {
                if (pos==bank.Length) return false;
                index=bank[pos++] | ((token&1)<<8);
                distance=1+((token>>1)&63);
                if (distance==1 && index-previous<=127) return false;
            }
            else index=previous+token;
            if (index<=previous || index>=512) return false;
            if (!output.IsEmpty) Run(bank,output,previous,index,basis);
            int bit=(bank[2+index/8]>>(index&7))&1;
            if (token==0)
            {
                int code=upper|bit;
                int next=code>basis ? code-1 : code;
                if (Math.Abs(next-basis)<=(packed ? 4 : 64)) return false;
                basis=next;
            }
            else basis+=((basis-distance)&1)==bit ? -distance : distance;
            if ((uint)basis>254) return false;
            previous=index;
        }
        if (!output.IsEmpty) Run(bank,output,previous,512,basis);
        return true;

        static void Run(ReadOnlySpan<byte> bank,Span<byte> dest,int start,int end,int basis)
        {
            for (int j=start;j<end;j++)
                dest[j]=(byte)(basis+(((bank[2+j/8]>>(j&7))^basis)&1));
        }
    }

    internal static Block[] Decode(ReadOnlySpan<byte> p, ulong first, ulong gap, byte formats)
    {
        var blocks = new Block[1+(p[4]>>4)];
        byte flags = (byte)((p[4]&3)|8);
        var body=p[12..^4];
        for (int i=0;i<blocks.Length;i++)
        {
            var samples = new byte[Wire.Samples];
            int basis=body[0], exceptions=body[1];
            if ((exceptions>=130)!=(formats==4))
                throw new InvalidDataException("Unnegotiated predictor");
            if (exceptions>=130)
            {
                if (!Predict(body[..exceptions],samples)) throw new InvalidDataException("Invalid predictor bank");
                body=body[exceptions..];
            }
            else if (exceptions is >=0x21 and <=0x32 or >=0x51 and <=0x74)
            {
                int length=MovingLength(exceptions);
                if ((formats&(exceptions>=0x51 ? 16 : 8))==0 || !Moving(body[..length],samples))
                    throw new InvalidDataException("Invalid or unnegotiated moving pair");
                body=body[length..];
            }
            else if (exceptions==0x81)
            {
                if ((formats&32)==0) throw new InvalidDataException("Unnegotiated sparse plane");
                int length=Sparse(body,samples);
                if (length==0) throw new InvalidDataException("Invalid sparse plane");
                body=body[length..];
            }
            else if (exceptions==0x80)
            {
                if ((formats&2)==0) throw new InvalidDataException("Unnegotiated ternary bank");
                samples.AsSpan().Fill((byte)basis);
                ulong map=ReadUInt64LittleEndian(body[2..]);
                int signs=10+BitOperations.PopCount(map), maskIndex=10, bit=0;
                while (map!=0)
                {
                    int start=8*BitOperations.TrailingZeroCount(map);
                    uint mask=body[maskIndex++];
                    while (mask!=0)
                    {
                        int sign=(body[signs+bit/8]>>(bit&7))&1;
                        samples[start+BitOperations.TrailingZeroCount(mask)]=(byte)(basis-1+2*sign);
                        bit++;
                        mask&=mask-1;
                    }
                    map&=map-1;
                }
                body=body[(signs+(bit+7)/8)..];
            }
            else
            {
                for (int j=0;j<samples.Length;j++)
                {
                    int bit=(body[2+j/8]>>(j%8))&1;
                    samples[j]=unchecked((byte)(basis+(bit^(basis&1))));
                }
                body=body[66..];
                for (int j=0;j<exceptions;j++)
                {
                    int index=body[0]+((body[1]&1)<<8);
                    samples[index]=(byte)((body[1]&254)|(samples[index]&1));
                    body=body[2..];
                }
            }
            blocks[i]=new Block(first,samples,i==0 ? gap : 0,i==0 ? flags : (byte)8);
            first+=Wire.Samples;
        }
        return blocks;
    }
}
