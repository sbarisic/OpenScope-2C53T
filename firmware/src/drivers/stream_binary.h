#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

/* Narrow signals often alternate between adjacent ADC codes. Keep every
 * low bit and explicitly record any outlier. The group has room for six
 * banks of 84 bytes apiece. A miss leaves the FPGA body untouched. */
#define STR_PAIR_MAX 84u
#define STR_GROUP_MAX 6u

/* Fold eight parity bits in one multiply. Each byte holds a low
 * and high nibble bit. No partial product exceeds 17*(1+2+4+8). */
static inline unsigned str_lanes(uint32_t a, uint32_t b)
{
    uint32_t lanes=(a&0x01010101u) | ((b&0x01010101u)<<4);
    return (lanes*0x01020408u)>>24;
}

/* For a cluster of three adjacent codes use a sparse plane of
 * deviations from the center and one sign bit per deviation. The sum
 * of absolute distances equals the number of changed low bits only
 * when every sample is exactly center, center-1 or center+1. */
static inline unsigned str_ternary(const uint8_t *samples, unsigned center, uint8_t *out)
{
    uint8_t signs[16];
    unsigned bytes=10, changes=0, distance=0, sign=0;
    memset(out+2,0,8);
    for (unsigned i=0;i<512;i+=8) {
        uint32_t a,b, ref=center*0x01010101u;
        __builtin_memcpy(&a,samples+i,4);
        __builtin_memcpy(&b,samples+i+4,4);
        if (a==ref && b==ref) continue;
#if defined(__ARM_FEATURE_SIMD32) && !defined(STREAM_TEST)
        distance+=__USAD8(a,ref)+__USAD8(b,ref);
#else
        for (unsigned j=i;j<i+8;j++)
            distance+=samples[j]>center ? samples[j]-center : center-samples[j];
#endif
        if (distance>128) return 0;
        unsigned mask=str_lanes(a^ref,b^ref);
        out[2+i/64]|=(uint8_t)(1u<<((i/8)&7));
        out[bytes++]=(uint8_t)mask;
        while (mask) {
            unsigned j=i+__builtin_ctz(mask);
            sign|=(samples[j]>center)<<(changes&7);
            if (!(++changes&7)) {
                signs[changes/8-1]=(uint8_t)sign;
                sign=0;
            }
            mask&=mask-1;
        }
    }
    if (changes!=distance) return 0;
    if (changes&7) signs[changes/8]=(uint8_t)sign;
    unsigned n=(changes+7)/8;
    if (bytes+n>STR_PAIR_MAX) return 0;
    out[0]=(uint8_t)center;
    out[1]=0x80;
    memcpy(out+bytes,signs,n);
    return bytes+n;
}

/* Closely spaced changes often occur next to a square-wave edge.
 * Pack complete tokens low nibble first. With a sparse parity plane
 * the move list may use some of the space that plane saves. */
static inline unsigned str_hop(uint8_t *dest, unsigned used, unsigned distance,
                               unsigned gap, unsigned index, unsigned code, unsigned limit)
{
    unsigned token, length;
    if (distance==1 && gap<=4) {
        token=gap-1; length=1;
    } else if (gap==1 && distance<=3) {
        token=distance+2; length=1;
    } else if (distance==1 && gap<=20) {
        token=6 | ((gap-5)<<4); length=2;
    } else if (distance<=4) {
        length=3;
        /* The low nibble stores the high index bit with the distance. */
        token=(5+distance*2+(index>>8)) | ((index&255)<<4);
    } else {
        token=15 | (index<<4) | ((code&254)<<12); length=5;
    }
    if (used+length>limit) return 0;
    uint8_t *p=dest+(used>>1);
    if (used&1) token=(token<<4)|*p;
    p[0]=(uint8_t)token;
    if (length+(used&1)>2) p[1]=(uint8_t)(token>>8);
    if (length+(used&1)>4) p[2]=(uint8_t)(token>>16);
    return used+length;
}

/* An 8-byte bitmap marks parity bytes that differ from the fill value.
 * Count bytes first to avoid building an oversized bank. Check again before
 * modifying the original plane. Scratch no longer holds live samples. */
static inline unsigned str_sparse_plane(uint8_t *out, uint8_t *scratch,
                                         const uint8_t *tokens, unsigned hops)
{
    unsigned zeros=0, ones=0;
    unsigned count=(hops+1)/2;
#if defined(__ARM_FEATURE_SIMD32) && !defined(STREAM_TEST)
    /* Saturating byte subtraction yields exactly one for each 00
     * (respectively FF) lane and zero for every other byte. */
    for (unsigned i=0;i<64;i+=4) {
        uint32_t v;
        __builtin_memcpy(&v,out+2+i,4);
        zeros=__USADA8(__UQSUB8(0x01010101u,v),0,zeros);
        ones=__USADA8(__UQSUB8(v,0xfefefefeu),0,ones);
    }
#else
    for (unsigned i=0;i<64;i++) {
        zeros+=out[2+i]==0;
        ones+=out[2+i]==255;
    }
#endif
    unsigned saved=ones>zeros ? ones : zeros;
    if (saved<=9 || 75+count-saved>STR_PAIR_MAX) return 0;
    uint8_t fill=ones>zeros ? 255 : 0;
    unsigned pos=11;
    for (unsigned i=0;i<8;i++) {
        unsigned mask=0;
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 8
#endif
        for (unsigned j=0;j<8;j++) {
            uint8_t v=out[2+i*8+j];
            if (v!=fill) {
                mask|=1u<<j;
                scratch[pos++]=v;
            }
        }
        scratch[3+i]=(uint8_t)mask;
    }
    if (pos>=66 || pos+count>STR_PAIR_MAX) return 0;
    scratch[0]=out[0];
    scratch[1]=0x81;
    scratch[2]=(uint8_t)(hops | (fill&128));
    memcpy(out,scratch,pos);
    memcpy(out+pos,tokens,count);
    return pos+count;
}

/* Return the number of bytes written, or zero to retain the original.
 * Read FPGA mode 1 only. Fast path: four small steps with no absolute
 * escapes. A lookup returns four cumulative differences modulo 256. */
static inline unsigned str_binary(const uint8_t *p, unsigned n,
                                  uint8_t *samples, uint8_t *out, unsigned formats)
{
    if (n<129 || n>145 || (p[0]&3)!=3) return 0;
    unsigned src=128, prev=0, sum=0;
    for (unsigned i=0;i<128;i++) {
        unsigned codes=p[i];
#if defined(__ARM_FEATURE_SIMD32) && !defined(STREAM_TEST)
        /* A sum of at most four unit steps cannot equal -128. Mark
         * escape groups in the table to avoid a second code scan. */
#define STR_BIN_DS(x) (((x)&3)==2 ? -1 : (int)((x)&3))
#define STR_BIN_ACC(a,b,c,d) ((uint32_t)(uint8_t)(a) | ((uint32_t)(uint8_t)(a+b)<<8) | \
            ((uint32_t)(uint8_t)(a+b+c)<<16) | ((uint32_t)(uint8_t)(a+b+c+d)<<24))
#define STR_BIN_DELTA(x) (((x)&((x)>>1)&0x55) ? 0x80808080u : STR_BIN_ACC(STR_BIN_DS(x),STR_BIN_DS((x)>>2),STR_BIN_DS((x)>>4),STR_BIN_DS((x)>>6)))
#define STR_BIN_ROW4(x) STR_BIN_DELTA(x),STR_BIN_DELTA(x+1),STR_BIN_DELTA(x+2),STR_BIN_DELTA(x+3)
#define STR_BIN_ROW16(x) STR_BIN_ROW4(x),STR_BIN_ROW4(x+4),STR_BIN_ROW4(x+8),STR_BIN_ROW4(x+12)
#define STR_BIN_ROW64(x) STR_BIN_ROW16(x),STR_BIN_ROW16(x+16),STR_BIN_ROW16(x+32),STR_BIN_ROW16(x+48)
        static const uint32_t steps[]={
            STR_BIN_ROW64(0),STR_BIN_ROW64(64),STR_BIN_ROW64(128),STR_BIN_ROW64(192)
        };
#undef STR_BIN_ROW64
#undef STR_BIN_ROW16
#undef STR_BIN_ROW4
#undef STR_BIN_DELTA
#undef STR_BIN_ACC
#undef STR_BIN_DS
        uint32_t d=steps[codes];
        if (d!=0x80808080u) {
            uint32_t four=__UADD8(d,prev*0x01010101u);
            sum=__USADA8(four,0,sum);
            __builtin_memcpy(samples+4*i,&four,4);
            prev=four>>24;
            continue;
        }
#endif
#if defined(__ARM_FEATURE_SIMD32) && defined(__GNUC__) && !defined(__clang__) && !defined(STREAM_TEST)
#pragma GCC unroll 4
#endif
        for (unsigned j=0;j<4;j++,codes>>=2) {
            unsigned code=codes&3;
            if (code==3) {
                if (src==n) return 0;
                prev=p[src++];
            } else prev=(prev+(code==2 ? 255u : code))&255u;
            sum+=prev;
            samples[i*4+j]=(uint8_t)prev;
        }
    }
    if (src!=n) return 0;
    /* D=2, explicitly negotiated. A square wave often occupies two
     * adjacent codes per plateau, but a different pair after each edge.
     * Each exception moves the lower bound just enough to include the
     * actual sample. The index and original code stay lossless. */
    bool moving=(formats&8)!=0;
    unsigned base=sum>>9, bytes=66, last=0;
    /* A large fractional mean usually indicates dense alternation,
     * where the one-bit plane is cheaper and faster. */
    unsigned part=sum&511;
    if ((!moving || n==129) && (formats&2) && (part<=102 || part>=410)) {
        unsigned length=str_ternary(samples,(sum+256)>>9,out);
        if (length) return length;
    }
    if (moving && (base==255 || (unsigned)samples[0]-base>1))
        base=samples[0]==255 ? 254 : samples[0];
    unsigned hops=0;
    uint8_t tokens[32];
    unsigned limit=(formats&32) ? 64 : 36;
    /* Preserve byte tokens on wide transitions where literals dominate.
     * This small probe only selects the codec. Every sample still goes
     * through the lossless bounds check below. */
    bool compact=(formats&16) && n>=131;
    if (compact) {
        unsigned low=samples[0], high=low;
        for (unsigned j=64;j<512;j+=64) {
            if (samples[j]<low) low=samples[j];
            if (samples[j]>high) high=samples[j];
        }
        compact=high-low<=7;
    }
    out[0]=(uint8_t)base;
#if defined(__ARM_FEATURE_SIMD32) && !defined(STREAM_TEST)
    uint32_t repeat=base*0x01010101u;
#endif
    for (unsigned i=0;i<512;i+=8) {
        uint32_t a,b;
        __builtin_memcpy(&a,samples+i,4);
        __builtin_memcpy(&b,samples+i+4,4);
        out[2+i/8]=(uint8_t)str_lanes(a,b);
#if defined(__ARM_FEATURE_SIMD32) && !defined(STREAM_TEST)
        if (((__USUB8(a,repeat)|__USUB8(b,repeat)) & 0xfefefefeu)==0) continue;
#endif
        for (unsigned j=i;j<i+8;j++) {
            if ((unsigned)samples[j]-base<=1) continue;
            if (bytes==STR_PAIR_MAX) return 0;
            if (moving) {
                unsigned next=samples[j]-(samples[j]>base);
                unsigned distance=next>base ? next-base : base-next;
                base=next;
#if defined(__ARM_FEATURE_SIMD32) && !defined(STREAM_TEST)
                repeat=base*0x01010101u;
#endif
                /* The parity bit selects which side of the previous
                 * pair moved. Short hops need only an index delta. */
                unsigned gap=j-last;
                last=j;
                if (compact) {
                    hops=str_hop(tokens,hops,distance,gap,j,samples[j],limit);
                    if (!hops) return 0;
                    continue;
                }
                if (distance==1 && gap<=127) {
                    out[bytes++]=(uint8_t)gap;
                    continue;
                }
                if (distance<=64) {
                    if (bytes+2>STR_PAIR_MAX) return 0;
                    out[bytes++]=(uint8_t)(128 | ((distance-1)<<1) | (j>>8));
                    out[bytes++]=(uint8_t)j;
                    continue;
                }
                if (bytes+3>STR_PAIR_MAX) return 0;
                out[bytes++]=0;
            }
            out[bytes++]=(uint8_t)j;
            out[bytes++]=(uint8_t)((j>>8) | (samples[j]&254));
        }
    }
    if (hops) {
        if ((formats&32) && hops>=20) {
            unsigned size=str_sparse_plane(out,samples,tokens,hops);
            if (size) return size;
            if (hops>36) return 0;
        }
        memcpy(out+66,tokens,(hops+1)/2);
        out[1]=(uint8_t)(0x50+hops);
        return 66+((hops+1)>>1);
    }
    out[1]=(uint8_t)(moving && bytes>66 ? 0x20+bytes-66 : (bytes-66)/2);
    return bytes;
}
