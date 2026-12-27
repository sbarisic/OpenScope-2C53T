#pragma once
#include <stdint.h>
#include <string.h>

/* Raw-bank fallback for signals with repeated cycles. The lag is local
 * to one bank. A poor match costs CPU time but never extra wire bytes.
 * All packed lanes are little-endian, just like the stream CRC input. */
static inline uint32_t period_word(const uint8_t *p)
{
    uint32_t x;
    __builtin_memcpy(&x,p,4);
    return x;
}

static inline unsigned period_cost(uint32_t a, uint32_t b)
{
#if defined(__ARM_FEATURE_SIMD32) && !defined(STREAM_TEST)
    return __USAD8(a,b);
#else
    unsigned sum=0;
    for (unsigned i=0;i<4;i++,a>>=8,b>>=8)
        sum+=(a&255)>(b&255) ? (a&255)-(b&255) : (b&255)-(a&255);
    return sum;
#endif
}

static inline uint32_t period_zigzag(uint32_t a, uint32_t b)
{
    /* Bytewise modular subtraction, interpreted as signed residuals. */
#if defined(__ARM_FEATURE_SIMD32) && !defined(STREAM_TEST)
    uint32_t v=__USUB8(a,b);
#else
    uint32_t v=0;
    for (unsigned i=0;i<32;i+=8)
        v|=(((a>>i)-(b>>i))&255u)<<i;
#endif
    return ((v&0x7f7f7f7fu)<<1) ^ (((v>>7)&0x01010101u)*255u);
}

static inline uint32_t period_pack4(uint32_t v, unsigned bits)
{
    return (v&255) | ((v>>8&255)<<bits) | ((v>>16&255)<<(2*bits)) | ((v>>24)<<(3*bits));
}

/* The caller provides a distinct 512-byte work area. No state crosses
 * blocks. Return 512 without touching the original if packing loses. */
static inline unsigned str_period(uint8_t *p, uint8_t *work)
{
    unsigned best=~0u, lag=1;
    /* Compare 36 samples spread over the bank. Discard a candidate
     * as soon as its partial cost cannot beat the incumbent. Keep the
     * constant addresses word-aligned for the Cortex-M4's USAD8. */
    for (unsigned k=1;k<=128;k++) {
        unsigned score=k/2;
        #define PERIOD_PAIR(i) period_cost(period_word(p+(i)),period_word(p+(i)-k))
        score+=PERIOD_PAIR(132)+PERIOD_PAIR(320)+PERIOD_PAIR(480);
        if (score>=best) continue;
        score+=PERIOD_PAIR(196)+PERIOD_PAIR(388)+PERIOD_PAIR(236);
        if (score>=best) continue;
        score+=PERIOD_PAIR(404)+PERIOD_PAIR(280)+PERIOD_PAIR(172);
        #undef PERIOD_PAIR
        if (score<best) {
            best=score;
            lag=k;
            if (best==0) break;
        }
    }
    if (best>900) return 512;
    unsigned prefix=(lag+7)&~7u, groups=(512-prefix)/8;
    unsigned n=1+prefix+(groups+1)/2;
    work[0]=(uint8_t)lag;
    uint8_t *widths=work+1+prefix;
    for (unsigned g=0;g<groups;g++) {
        unsigned i=prefix+8*g;
        uint32_t a=period_zigzag(period_word(p+i),period_word(p+i-lag));
        uint32_t b=period_zigzag(period_word(p+i+4),period_word(p+i+4-lag));
        uint32_t v=a|b;
        v|=v>>16;
        v|=v>>8;
        unsigned bits=32u-__builtin_clz(((v&255u)<<1)|1u)-1u;
        if (g&1) widths[g/2]|=(uint8_t)(bits<<4);
        else widths[g/2]=(uint8_t)bits;
        if (!bits) continue;
        if (n+bits>=512) return 512;
        uint64_t word=period_pack4(a,bits) | ((uint64_t)period_pack4(b,bits)<<(4*bits));
        if (n<=504) __builtin_memcpy(work+n,&word,8);
        else __builtin_memcpy(work+n,&word,bits);
        n+=bits;
    }
    __builtin_memcpy(work+1,p,prefix);
    __builtin_memcpy(p,work,n);
    return n;
}

/* Recover mode 1 only when a large step bank merits a lag trial. Leave
 * the original bank intact for the delta and sparse encoders to compete.
 * On malformed input never pass a partial reconstruction to str_period. */
static inline unsigned str_period_steps(const uint8_t *p, unsigned n,
                                        uint8_t *candidate, uint8_t *work)
{
    if (n<280 || n>=512 || (p[0]&3)!=3) return 512;
    unsigned src=128, x=0;
    for (unsigned i=0;i<128;i++) {
        unsigned selectors=p[i];
#pragma GCC unroll 4
        for (unsigned k=0;k<4;k++) {
            unsigned symbol=(selectors>>(2*k))&3;
            if (symbol==3) {
                if (src==n) return 512;
                x=p[src++];
            } else x=(x+(symbol==2 ? 255u : symbol))&255u;
            candidate[i*4+k]=(uint8_t)x;
        }
    }
    return src==n ? str_period(candidate,work) : 512;
}
