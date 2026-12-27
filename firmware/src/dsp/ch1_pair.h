#ifndef CH1_PAIR_H
#define CH1_PAIR_H
#include <stdbool.h>
#include <stdint.h>

/* Research kernel only. No target may select this path from an edge fit
 * alone. The caller must validate identity, timing and bandwidth first. */
enum { PAIR_COUNT=1024, PAIR_RADIUS=8, PAIR_TAPS=17, PAIR_Q=16384,
       PAIR_FIRST=1+PAIR_RADIUS, PAIR_END=PAIR_COUNT-PAIR_RADIUS };

typedef struct {
    int16_t tap[PAIR_TAPS];
    int32_t bias;
} pair_filter_t;

/* A and B have an invalid byte at zero. Retain the original time origin.
 * Only [2*PAIR_FIRST,2*PAIR_END) may enter an analysis or display.
 * Do not wrap the filter from one end of the record to the other.
 * Reject the entire reconstruction on clipping, including FIR overshoot. */
static inline bool pair_reconstruct(uint8_t *out, const uint8_t *a, const uint8_t *b,
                                    const pair_filter_t *profile)
{
    int sum=0;
    for (unsigned j=0;j<PAIR_TAPS;j++) sum+=profile->tap[j];
    if (sum<PAIR_Q*85/100 || sum>PAIR_Q*115/100 ||
        profile->bias < -32*PAIR_Q || profile->bias > 32*PAIR_Q) return false;
    for (unsigned i=1;i<PAIR_COUNT;i++)
        if (!a[i] || !b[i] || a[i]>=227 || b[i]>=227) return false;
    for (unsigned i=PAIR_FIRST;i<PAIR_END;i++) {
        /* Even 17 full-scale signed coefficients * 226 fit int32_t. */
        int32_t acc=profile->bias+PAIR_Q/2;
        for (unsigned j=0;j<PAIR_TAPS;j++)
            acc+=profile->tap[j]*b[i-PAIR_RADIUS+j];
        if (acc<PAIR_Q || acc>=227*PAIR_Q) return false;
        out[2*i]=a[i];
        out[2*i+1]=(uint8_t)(acc/PAIR_Q);
    }
    return true;
}
#endif
