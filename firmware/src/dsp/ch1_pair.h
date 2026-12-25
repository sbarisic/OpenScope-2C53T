/* Display-only CH1 reconstruction. Both ADCs sample the same input at
 * 125 MS/s. B follows A by ~3.64 ns on our V1.4 with the stock PLL.
 * Raw buffers, calibration tables and remote waveform data stay intact. */
#ifndef CH1_PAIR_H
#define CH1_PAIR_H
#include <stdint.h>
#include <stdbool.h>

enum { CH1_PAIR_LANE=1024, CH1_PAIR_SKIP=2, CH1_PAIR_SIZE=2048 };

static inline bool ch1_pair_eligible(unsigned mask, unsigned rate, bool ordered,
                                     bool peak, bool averaged)
{
    return mask==1 && rate<=4 && ordered && !peak && !averaged;
}

static inline void ch1_pair_build(uint8_t *out, const uint8_t *a, const uint8_t *b)
{
    /* Kaiser (beta=4.4) windowed sinc, +0.045 lane samples and 1/1.02245
     * AC gain, Q14. Match B's mean to A's in each record. Never include
     * the first SPI byte in the mean, the filter, or the spectrum. */
    static const int16_t taps[9]={11,-67,211,-609,15975,666,-221,69,-11};
    int sa=0, sb=0;
    for (unsigned i=1;i<CH1_PAIR_LANE;i++) {
        sa+=a[i];
        sb+=b[i];
    }
    const int bias=(int)(((int64_t)sa*16384-(int64_t)sb*16024)/(CH1_PAIR_LANE-1));
    for (unsigned i=1;i<CH1_PAIR_LANE;i++) {
        int acc=bias+8192;
        if (i>=5 && i+4<CH1_PAIR_LANE) {
            for (unsigned j=0;j<9;j++) acc+=b[i-4+j]*taps[j];
        } else {
            /* No wrap across the capture boundary. */
            acc+=b[i]*16024;
        }
        int v=acc>>14;
        out[2*i]=a[i];
        out[2*i+1]=(uint8_t)(v<0?0:v>227?227:v);
    }
    out[0]=out[1]=out[2];
}

/* The timing worker has room for 1024 samples. Preserve the full time
 * span on slower signals. Above 32 cycles, use the centre of the paired
 * record to extend its six-samples-per-period limit. */
static inline bool ch1_pair_fast(const uint8_t *a)
{
    unsigned lo=255,hi=0;
    for (unsigned i=1;i<CH1_PAIR_LANE;i++) {
        if (a[i]<lo) lo=a[i];
        if (a[i]>hi) hi=a[i];
    }
    unsigned n=0;
    bool armed=false;
    for (unsigned i=1;i<CH1_PAIR_LANE;i++) {
        if (a[i]<(2*lo+hi)/3) armed=true;
        if (armed && a[i]>(lo+2*hi)/3) {
            if (++n>=32) return true;
            armed=false;
        }
    }
    return false;
}
#endif
