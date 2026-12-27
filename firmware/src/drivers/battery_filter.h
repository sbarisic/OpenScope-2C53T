/* One window per second. ADC pairs are collected by the 1 kHz scan tick. */
#ifndef BATTERY_FILTER_H
#define BATTERY_FILTER_H
#include "battery.h"

#define BAT_LOW_COUNT 2049u /* last code below 3300 mV with legacy scale is 2048 */
#define BAT_HYST 11         /* mV each side of a stock boundary */
#define BAT_REF_MV 1200u    /* AT32F403A nominal VINTRV, not per-unit calibrated */
#define BAT_DIVIDER 2u      /* assumed PB1 voltage divider */

typedef struct {
    uint16_t raw[BAT_SAMPLES], ref[BAT_SAMPLES];
    unsigned count;
} battery_window_t;

typedef struct {
    battery_info_t info;
    uint32_t q4;
    uint8_t band, valid_run, pending, pin_run;
} battery_filter_t;

static inline unsigned battery_ratio(unsigned raw, unsigned ref)
{
    return (raw * BAT_DIVIDER * BAT_REF_MV + ref/2) / ref;
}

/* Recovered factory voltages, now applied to reference-compensated mV. */
static const uint16_t battery_bounds[] = {0,3680,3740,3770,3790,3820,3870,3920,3980,4060};
static const uint8_t battery_levels[] = {5,15,30,40,50,60,70,80,90,100};

static inline unsigned battery_sort(uint16_t *s, unsigned n)
{
    for (unsigned i=1; i<n; ++i) {
        uint16_t x=s[i];
        unsigned j=i;
        while (j && s[j-1]>x) {
            s[j]=s[j-1];
            --j;
        }
        s[j]=x;
    }
    unsigned trim=n/8, total=0;
    for (unsigned i=trim; i<n-trim; ++i) total+=s[i];
    unsigned used=n-2*trim;
    return used ? (total+used/2)/used : 0;
}

/* Reuse the two arrays once sampling stops. No sorting or division in the ISR. */
static inline void battery_filter(battery_filter_t *f, battery_window_t *w,
                                  unsigned pins, unsigned usb)
{
    battery_info_t *b=&f->info;
    b->usb=usb;
    b->pins=pins;
    if (pins!=f->pending) {
        f->pending=pins;
        f->pin_run=0;
    }
    if (f->pin_run<3) ++f->pin_run;
    if (f->pin_run==3) b->state=pins;
    ++b->tick;

    unsigned nr=0, n=0, refs=0;
    for (unsigned i=0; i<w->count; ++i) {
        unsigned raw=w->raw[i], ref=w->ref[i];
        if (!raw || raw>=4095) continue;
        w->raw[nr++]=raw;
        /* Reject missing, clipped or implausible reference measurements. */
        if (ref<1260 || ref>1966) continue;
        refs+=ref;
        w->ref[n++]=battery_ratio(raw,ref);
    }
    b->valid=n;
    b->raw=battery_sort(w->raw,nr);
    b->ref=n ? (refs+n/2)/n : 0;
    b->supply=n ? (4096u*BAT_REF_MV*n + refs/2)/refs : 0;
    b->sample=battery_sort(w->ref,n);
    b->spread=n ? w->ref[n-1]-w->ref[0] : 0;

    /* Independent raw median, even if the reference fails. Never use an
     * invalid or stale window to advance the shutdown timer. */
    unsigned median=nr ? w->raw[nr/2] : 0;
    if (nr<48 || median<1422 || median>=BAT_LOW_COUNT || b->state==BAT_CHARGING)
        b->low=0;
    else if (b->low<255) ++b->low;

    b->mv=b->pct=0;
    if (n<48 || b->sample<2500 || b->sample>6000) {
        f->valid_run=0;
        f->q4=0;
        return;
    }
    if (f->valid_run<3) {
        f->q4=b->sample*16u;
        if (++f->valid_run<3) return;
        f->band=0;
        while (f->band<9 && b->sample>=battery_bounds[f->band+1]) ++f->band;
    } else {
        f->q4=(7u*f->q4+16u*b->sample+4u)/8u;
        int mv=(f->q4+8u)/16u;
        while (f->band<9 && mv>=battery_bounds[f->band+1]+BAT_HYST) ++f->band;
        while (f->band && mv<battery_bounds[f->band]-BAT_HYST) --f->band;
    }
    b->mv=(f->q4+8u)/16u;
    b->pct=battery_levels[f->band];
}
#endif