#pragma once
#include <stdint.h>
#include <string.h>

/* Optional second stage for A5. The producer owns the entire unpublished
 * 512-byte body until submit(). Never expand a block, including its header.
 * A predictor id >=4 always requires codec mask bit 4. */
static inline unsigned str_repack(uint8_t *p, unsigned n, uint8_t *prediction)
{
    if (*prediction == 0 && n > 66 && n < 512) {
        /* A repeat bitmap on a quiet ADC usually has dozens of literals
         * but only two or three distinct codes. Retain the bitmap exactly. */
        uint8_t *lit = p+64;
        unsigned count = n-64, low = lit[0], high = low;
        for (unsigned i=1; i<count; i++) {
            if (lit[i]<low) low=lit[i];
            if (lit[i]>high) high=lit[i];
            if (high-low>15) return n;
        }
        unsigned bits = high-low < 4 ? 2 : 4;
        unsigned per = 8/bits, bytes = (count+per-1)/per;
        if (65+bytes >= n) return n;
        /* Load the full first group before overwriting even the base. */
        for (unsigned i=0, j=1; i<count; j++) {
            unsigned v = 0;
            for (unsigned shift=0; shift<8 && i<count; shift+=bits)
                v |= (lit[i++]-low) << shift;
            lit[j]=(uint8_t)v;
        }
        lit[0]=(uint8_t)low;
        *prediction=bits==2 ? 4 : 5;
        return 65+bytes;
    }
    if (*prediction == 1 && n == 129 && (p[0]&3)==3) {
        /* One absolute code followed only by -1/0/+1. Encode zero as
         * a repeat, and keep just one direction bit per nonzero step.
         * Use spare body space as scratch. Reject a second escape. */
        uint8_t *masks=p+129, *signs=masks+64;
        unsigned changes=0, acc=0;
        for (unsigned i=0; i<64; i++) {
            unsigned codes = p[i*2] | ((unsigned)p[i*2+1]<<8);
            if (!i) codes &= ~3u;
            if (codes & (codes>>1) & 0x5555u) return n;
            unsigned changes8=(codes | (codes>>1)) & 0x5555u;
            unsigned mask=0;
            while (changes8) {
                unsigned bit=__builtin_ctz(changes8);
                mask |= 1u << (bit/2);
                acc |= ((codes>>(bit+1))&1u) << (changes&7);
                if ((++changes&7)==0) {
                    signs[changes/8-1]=(uint8_t)acc;
                    acc=0;
                }
                changes8 &= changes8-1;
            }
            masks[i]=(uint8_t)~mask;
        }
        if (changes>504) return n;
        if (changes&7) signs[changes/8]=(uint8_t)acc;
        memcpy(p,masks,64);
        p[0]&=0xfe;
        p[64]=p[128];
        unsigned bytes=(changes+7)/8;
        memcpy(p+65,signs,bytes);
        *prediction=6;
        return 65+bytes;
    }
    return n;
}

/* The FPGA step code stores +/-1 directly, then one absolute byte
 * per larger step. Preserve the 128-byte plane and first sample. Pack
 * only the remaining escapes. Tag 15 was previously invalid (sparse
 * lag). All offsets are modulo 256 and each block is independent. */
static inline unsigned str_delta(uint8_t *p, unsigned n, uint8_t *mode, uint8_t *scratch)
{
    if (*mode!=1 || n<155 || n>=512 || (p[0]&3)!=3) return n;
    unsigned src=129, dst=0, prev=p[128], word=0, used=0;
    for (unsigned i=1;i<512;i++) {
        unsigned token=(p[i/4]>>(2*(i%4)))&3;
        if (token!=3) {
            prev+=token==2 ? -1 : (int)token;
            continue;
        }
        if (src==n) return n;
        unsigned sample=p[src++];
        unsigned delta=(sample-prev)&255;
        prev=sample;
        unsigned code, bits;
        switch (delta) {
        case 2:   code=0; bits=2; break;
        case 254: code=1; bits=2; break;
        case 3:   code=2; bits=3; break;
        case 253: code=6; bits=3; break;
        case 4:   code=3; bits=4; break;
        case 252: code=11; bits=4; break;
        default:  code=7|(sample<<3); bits=11; break;
        }
        word|=code<<used;
        used+=bits;
        while (used>=8) {
            scratch[dst++]=(uint8_t)word;
            if (dst>=n-129) return n;
            word>>=8;
            used-=8;
        }
    }
    if (used) scratch[dst++]=(uint8_t)word;
    if (src!=n || dst>=n-129) return n;
    memcpy(p+129,scratch,dst);
    *mode=15;
    return 129+dst;
}

/* Compact runs of predictable samples without decoding them. One bit per
 * original mask byte marks a non-default byte, followed by those bytes in
 * order. Retain the entire literal section, including any packed offsets.
 * Use scratch for the new mask only. A raw bank is always left alone. */
static inline unsigned str_sparse(uint8_t *p, unsigned n, uint8_t *mode, uint8_t *scratch)
{
    if (n>=512 || *mode>=7) return n;
    unsigned paired = *mode==1 || *mode==2;
    unsigned width = paired ? 128 : 64;
    unsigned k = width/8;
    unsigned blank = paired ? 0 : 255;
    for (unsigned i=0;i<width;i+=8) {
        unsigned map=0;
        for (unsigned j=0;j<8;j++) {
            if (p[i+j]!=blank) {
                map|=1u<<j;
                scratch[k++]=p[i+j];
            }
        }
        scratch[i/8]=(uint8_t)map;
        if (k>=width) return n;
    }
    memcpy(p,scratch,k);
    memmove(p+k,p+width,n-width);
    *mode|=8;
    return k+n-width;
}
