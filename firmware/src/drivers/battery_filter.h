/* Pure battery estimator. Input is one burst per second, never LCD frames. */
#ifndef BATTERY_FILTER_H
#define BATTERY_FILTER_H
#include "battery.h"

#define BAT_BURST 9
#define BAT_LOW_COUNT 2049u /* last code below 3300 mV with legacy scale is 2048 */
#define BAT_HYST 6          /* about 11 mV on either side of a stock boundary */

typedef struct {
    battery_info_t info;
    uint16_t q4;
    uint8_t band, valid_run, pending, pin_run;
} battery_filter_t;

static inline uint16_t battery_mv(unsigned raw)
{
    return (raw * 7200u + 2048u) >> 12;
}

/* First ADC count in each stock V1.2.0 band, verified by binary replay. */
static const uint16_t battery_bounds[] = {0,2094,2128,2145,2157,2174,2202,2231,2265,2310};
static const uint8_t battery_levels[] = {5,15,30,40,50,60,70,80,90,100};

static inline void battery_filter(battery_filter_t *f, uint16_t samples[BAT_BURST],
                                  unsigned pins, unsigned usb)
{
    battery_info_t *b = &f->info;
    b->usb = usb;
    b->pins = pins;
    if (pins != f->pending) {
        f->pending = pins;
        f->pin_run = 0;
    }
    if (f->pin_run < 3) f->pin_run++;
    if (f->pin_run == 3) b->state = pins;
    ++b->tick;

    unsigned n = 0;
    for (unsigned i = 0; i < BAT_BURST; i++) {
        unsigned v = samples[i];
        if (v == 0 || v >= 4095) continue;
        unsigned j = n++;
        while (j && samples[j-1] > v) {
            samples[j] = samples[j-1];
            j--;
        }
        samples[j] = v;
    }
    b->valid = n;
    b->raw = n ? samples[n/2] : 0;
    b->spread = n ? battery_mv(samples[n-1]) - battery_mv(samples[0]) : 0;
    b->mv = b->pct = 0;
    if (n < 5 || battery_mv(b->raw) < 2500 || battery_mv(b->raw) > 6000) {
        b->low = f->valid_run = 0;
        f->q4 = 0;
        return;
    }
    /* Keep display smoothing and boot settling out of low voltage protection. */
    if (b->raw >= BAT_LOW_COUNT || b->state == BAT_CHARGING) b->low = 0;
    else if (b->low < 255) ++b->low;

    if (f->valid_run < 3) {
        /* Ignore boot transients rather than letting them bias the next minute. */
        f->q4 = b->raw * 16;
        if (++f->valid_run < 3) return;
        f->band = 0;
        while (f->band < 9 && b->raw >= battery_bounds[f->band+1]) f->band++;
    } else {
        f->q4 = (7u * f->q4 + 16u * b->raw + 4u) / 8u;
        int raw = (f->q4 + 8u) / 16u;
        while (f->band < 9 && raw >= battery_bounds[f->band+1] + BAT_HYST) f->band++;
        while (f->band && raw < battery_bounds[f->band] - BAT_HYST) f->band--;
    }
    b->mv = (f->q4 * 450u + 2048u) >> 12;
    b->pct = battery_levels[f->band];
}
#endif
