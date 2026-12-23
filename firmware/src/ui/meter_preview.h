/* Semantics for a future qualified meter-jack source. No source on
 * cap3_top is qualified. There is deliberately no scope ADC fallback. */
#ifndef METER_PREVIEW_H
#define METER_PREVIEW_H
#include <stdint.h>
#include <stdbool.h>
#include <math.h>

typedef struct {
    uint32_t time, range;
    float value;
    bool valid;
} preview_t;

typedef struct {
    preview_t live, high, low;
} preview_column_t;

/* A column spans one graph interval. Keep both extrema, even if the
 * estimate returns to baseline before a precision report arrives. */
static inline void preview_add(preview_column_t *p, bool qualified, uint32_t range,
                               uint32_t now, float value)
{
    if (!qualified || !isfinite(value)) { *p = (preview_column_t){0}; return; }
    if (p->live.range != range) *p = (preview_column_t){0};
    if (p->live.valid && (int32_t)(now - p->live.time) < 0) return;
    p->live = (preview_t){now,range,value,true};
    if (!p->high.valid || p->high.value < value) p->high = p->live;
    if (!p->low.valid || p->low.value > value) p->low = p->live;
}

static inline void preview_confirm(preview_column_t *p, uint32_t range, uint32_t acquired,
                                   float value, float tolerance, uint32_t window_ms)
{
    if (range != p->live.range || !isfinite(value)) { *p = (preview_column_t){0}; return; }
    if ((int32_t)(acquired - p->live.time) >= 0) p->live.valid = false;
    preview_t *ends[] = {&p->high, &p->low};
    for (unsigned i=0; i<2; ++i) {
        preview_t *e = ends[i];
        if (acquired - e->time <= window_ms && fabsf(e->value-value) <= tolerance)
            e->valid = false;
    }
}
#endif
