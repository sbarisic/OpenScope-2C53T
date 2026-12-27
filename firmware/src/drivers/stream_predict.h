#pragma once
#include <stdint.h>

/* Five-tap integer predictor for noisy signals. Only try this on FPGA
 * step banks with many absolute escapes. Read each ADC value exactly,
 * wrap prediction errors modulo 256 and never carry state across banks.
 * Return zero without touching the source if the bank does not fit. */
#define STR_PREDICT_MAX 252u

/* Offset indices by 12, so normal codes occupy the first 25 slots.
 * The low nibble gives the bit length, then bits to send low first.
 * Longer codes include the full residual in the top eight bits. */
#define CODE(len,v) ((len)|((v)<<4))
#define ESC(x) CODE(14,15|((x)<<6))
#define ESC4(x) ESC(x),ESC((x)+1),ESC((x)+2),ESC((x)+3)
#define ESC16(x) ESC4(x),ESC4((x)+4),ESC4((x)+8),ESC4((x)+12)
#define ESC64(x) ESC16(x),ESC16((x)+16),ESC16((x)+32),ESC16((x)+48)
static const uint32_t str_pred_codes[256] = {
    CODE(10,127|384|512),CODE(10,127|256|512),CODE(10,127|128|512),CODE(10,127|512),
    CODE(9,63|128|256),CODE(9,63|256),CODE(8,47|64|128),CODE(8,47|128),
    CODE(7,31|64),CODE(5,7|16),CODE(4,3|8),CODE(2,2),CODE(2,0),CODE(2,1),
    CODE(4,3),CODE(5,7),CODE(7,31),CODE(8,47),CODE(8,47|64),
    CODE(9,63),CODE(9,63|128),CODE(10,127),CODE(10,127|128),CODE(10,127|256),CODE(10,127|384),
    ESC(13),ESC(14),ESC(15),ESC64(16),ESC64(80),ESC64(144),ESC16(208),ESC16(224),ESC4(240)
};
#undef ESC64
#undef ESC16
#undef ESC4
#undef ESC
#undef CODE

static __attribute__((noinline)) unsigned str_predict(const uint8_t *p, unsigned n, uint8_t *out)
{
    if (n<220 || n>=512 || (p[0]&3)!=3) return 0;
    unsigned src=129, dst=2, x=p[128], word=0, bits=0, odd=0, even=0;
    out[0]=(uint8_t)x;
    /* Pack the four older taps into two pairs of signed halfwords.
     * Each new sample swaps odd/even lags and retires the oldest tap.
     * One unrolled group uses a single byte of FPGA selectors. */
    for (unsigned i=0;i<128;i++) {
        /* Avoid spending the whole bank budget on wide transitions.
         * The lag codec can still exploit periodic edges. */
        if (i==32 && dst>96) return 0;
        unsigned selectors=p[i];
#pragma GCC unroll 4
        for (unsigned k=0;k<4;k++) {
            if (!i && !k) continue;
#if defined(__ARM_FEATURE_SIMD32) && !defined(STREAM_TEST)
            int sum=__SMLAD(odd,0xffff0002u,5*x+4);
            sum=__SMLAD(even,0xffff0003u,sum);
#else
            int sum=(int)(5*x+2*(odd&255)+3*(even&255)+4)-(int)(odd>>16)-(int)(even>>16);
#endif
            unsigned estimate=i==0 || (i==1 && !k) ? x : (unsigned)sum>>3;
            unsigned next=(even<<16)|x;
            even=odd;
            odd=next;
            unsigned symbol=(selectors>>(k*2))&3;
            if (symbol==3) {
                if (src==n) return 0;
                x=p[src++];
            } else x=(x+(symbol==2 ? 255u : symbol))&255u;
            unsigned code=str_pred_codes[(x+12-estimate)&255];
            word|=(code>>4)<<bits;
            bits+=code&15;
            if (bits>=16) {
                if (dst==STR_PREDICT_MAX) return 0;
                uint16_t chunk=(uint16_t)word;
                __builtin_memcpy(out+dst,&chunk,2);
                dst+=2;
                word>>=16;
                bits-=16;
            }
        }
    }
    unsigned length=dst+((bits+7)>>3);
    if (src!=n || length>=n || length>STR_PREDICT_MAX) return 0;
    if (bits) out[dst++]=(uint8_t)word;
    if (bits>8) out[dst]=(uint8_t)(word>>8);
    out[1]=(uint8_t)length;
    return length;
}
