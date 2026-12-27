/* Monotonic milliseconds. Capture generation zero means no record. */
#ifndef MEASURE_SCHEDULE_H
#define MEASURE_SCHEDULE_H
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint32_t generation, submitted, captured, good;
    float hz;
    bool low;
} timing_clock_t;

static inline bool timing_due(const timing_clock_t *c, uint32_t generation,
                              uint32_t now, bool running)
{
    return generation && generation != c->generation &&
        (!running || !c->generation || now - c->submitted >= 180u);
}

static inline void timing_accept(timing_clock_t *c, uint32_t captured, float hz, bool low)
{
    c->captured = captured;
    c->low = low;
    if (hz > 0 || low) {
        c->good = captured;
        c->hz = low ? 0 : hz;
    }
}

static inline bool timing_expire(timing_clock_t *c, uint32_t now)
{
    if ((!c->hz && !c->low) || now - c->good < 2000u) return false;
    c->hz = 0;
    c->low = false;
    return true;
}
#endif
