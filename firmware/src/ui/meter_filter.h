#ifndef METER_FILTER_H
#define METER_FILTER_H
#include <stdint.h>
#include <stdbool.h>
#include <math.h>

/* Internal units are displayed counts. Seed on discontinuities. Smooth
 * jitter but follow the first clearly resolved edge with no extra report. */
typedef struct {
    float mean, noise, previous, shown;
    uint32_t tick;
    int8_t trend;
    bool valid;
} meter_filter_t;

static inline float meter_filter(meter_filter_t *s, float value, unsigned decimals,
                                 uint32_t tick)
{
    float scale = 1;
    while (decimals--) scale *= 10;
    float x = roundf(value * scale);
    uint32_t dt = tick - s->tick;
    float error = x - s->mean;
    float magnitude = fabsf(error);
    if (!s->valid || dt > 1000u || magnitude >= fmaxf(3.0f, 4*s->noise)) {
        *s = (meter_filter_t){.valid=true, .mean=x, .shown=x};
    } else {
        /* Estimate noise only inside the small-signal region. Clamp its
         * contribution so an oscillation cannot hide a real step. */
        s->noise += 0.125f * ((magnitude > 1 ? 1 : magnitude) - s->noise);
        int d = (x > s->previous) - (x < s->previous);
        s->trend = d && s->trend*d > 0 ? 2*d : d;
        float tau = s->trend*d == 2 ? 40 : 250;
        float elapsed = dt ? (float)dt : 1;
        s->mean += error * (elapsed / (tau + elapsed));
    }
    s->previous = x;
    s->tick = tick;
    /* Hysteresis prevents rounding a half-count average back and forth. */
    if (fabsf(s->mean-s->shown) >= 0.72f) s->shown = roundf(s->mean);
    return s->shown / scale;
}
#endif
