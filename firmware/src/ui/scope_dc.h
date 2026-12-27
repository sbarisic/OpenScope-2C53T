/* Absolute DC measurements on the stored scope record. */
#pragma once
#include "../dsp/adc_rail.h"
#include "../dsp/avg_sample.h"
#include "scope_record.h"
#include <math.h>
#include <stddef.h>

typedef struct {
    float max, min, avg, pp, rms;   /* volts at the selected probe factor */
    bool clipped, ac, no_ref, peak;
} scope_dc_t;

/* The reference is raw ADC Q8. Samples have already had the MCU offset
 * applied. Accumulate in signed Q8 around the same zero as the graticule.
 * Even 65535 full-scale squared samples fit in 64 bits. */
static inline bool scope_dc_measure(scope_dc_t *d, const volatile uint8_t *buf,
                                    const volatile int8_t *frac, uint16_t n,
                                    uint16_t raw_zero_q8, int offset, float k,
                                    bool dc, bool peak)
{
    *d = (scope_dc_t){ .ac = !dc, .no_ref = !raw_zero_q8 || !(k > 0), .peak = peak };
    /* In peak detect, discard the whole pair containing the suspect head. */
    unsigned first = peak ? (SCOPE_RECORD_HEAD_SKIP + 1u) & ~1u : SCOPE_RECORD_HEAD_SKIP;
    if (!buf || n <= first || (peak && (n & 1u))) return false;
    if (d->no_ref || d->ac) return true;
    const int32_t zero = (int32_t)raw_zero_q8 + offset * 256;
    int32_t lo = INT32_MAX, hi = INT32_MIN;
    int64_t sum = 0, squares = 0;
    for (unsigned i = first; i < n; ++i) {
        if (adc_on_rail(buf[i])) {
            d->clipped = true;
            return true;
        }
        int32_t v = avg_fine(buf, peak ? NULL : frac, i) - zero;
        if (v < lo) lo = v;
        if (v > hi) hi = v;
        sum += v;
        squares += (int64_t)v * v;
    }
    const float step = k / 256.0f;
    d->max = hi * step;
    d->min = lo * step;
    d->pp = (hi - lo) * step;
    /* Peak pairs preserve extremes, not the sample distribution. */
    if (!peak) {
        d->avg = ((float)sum / (n - first)) * step;
        d->rms = sqrtf((float)squares / (n - first)) * step;
    }
    return true;
}
