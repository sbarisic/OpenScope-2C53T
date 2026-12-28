/* One window per second. ADC pairs are collected by the 1 kHz scan tick. */
#ifndef BATTERY_FILTER_H
#define BATTERY_FILTER_H
#include "battery.h"

#define BAT_LOW_COUNT 2049u /* last code below 3300 mV with legacy scale is 2048 */
#define BAT_REF_MV 1200u    /* AT32F403A nominal VINTRV, not per-unit calibrated */
#define BAT_DIVIDER 2u      /* assumed PB1 voltage divider */

typedef struct {
    uint16_t raw[BAT_SAMPLES], ref[BAT_SAMPLES];
    unsigned count;
} battery_window_t;

typedef struct {
    battery_info_t info;
    uint32_t q4;
    uint8_t valid_run, pending, pin_run;
} battery_filter_t;

/* The power draw changes with the active design. Bridge only the display
 * from the last visible value while the new voltage filter settles. */
static inline uint8_t battery_handoff_pct(battery_info_t b, battery_info_t prior)
{
    uint32_t age=b.tick-prior.tick;
    if(!prior.mv || b.low || age>=30) return b.pct;
    if(!b.mv) return age<3 ? prior.pct : 0;
    if(b.pct<=5) return b.pct;
    return (uint8_t)(((30-age)*prior.pct+age*b.pct+15)/30);
}

static inline unsigned battery_ratio(unsigned raw, unsigned ref)
{
    return (raw * BAT_DIVIDER * BAT_REF_MV + ref/2) / ref;
}

typedef struct { uint16_t mv, bp; } battery_knot_t;

static inline unsigned battery_interpolate(unsigned mv, const battery_knot_t *curve,
                                           unsigned count)
{
    if (mv<=curve[0].mv) return 0;
    for (unsigned i=1;i<count;++i) {
        if (mv>curve[i].mv) continue;
        unsigned width=curve[i].mv-curve[i-1].mv;
        unsigned rise=curve[i].bp-curve[i-1].bp;
        return curve[i-1].bp+((mv-curve[i-1].mv)*rise+width/2)/width;
    }
    return curve[count-1].bp;
}

/* Provisional midpoint of two 25 C, 0.2 C pouch-cell discharge plots
 * (Honcell HCP104060 and FP 4064118, see docs/design/battery.md). Interpolate
 * in hundredths of a percent so minute-scale changes survive the fit. PB1 is
 * a voltage proxy, not a coulomb counter. Never use this for shutdown. */
static inline unsigned battery_capacity(unsigned mv)
{
    static const battery_knot_t curve[] = {
        {2800,0}, {3000,100}, {3200,250}, {3300,450}, {3400,910},
        {3500,1550}, {3600,2640}, {3680,3740}, {3700,4100}, {3740,5210},
        {3760,5650}, {3800,6300}, {3900,7580}, {3950,8220}, {4000,8700},
        {4050,9450}, {4100,9760}, {4150,10000}
    };
    return battery_interpolate(mv,curve,sizeof curve/sizeof curve[0]);
}

/* Minutes remaining under Normal load, scaled to 10000 at the 4016 mV
 * mark. Fit and extrapolated cutoff documented in docs/validation/battery.
 * Extend the top with the generic curve's increments for higher full marks.
 * This only changes the marked gauge, never the runtime or raw cutoff. */
static inline unsigned battery_gauge_weight(unsigned mv)
{
    static const battery_knot_t curve[] = {
        {3255,0}, {3400,1160}, {3550,2350}, {3650,3360}, {3730,5060},
        {3800,6160}, {3840,6660}, {3880,7990}, {3900,8420}, {3930,9260},
        {3950,9670}, {3980,9880}, {4016,10000}
    };
    if (mv>4016) return 10000+battery_capacity(mv)-battery_capacity(4016);
    return battery_interpolate(mv,curve,sizeof curve/sizeof curve[0]);
}

/* Stretch just the top segment for saved marks above the last generic knot. */
static inline uint8_t battery_display_pct(battery_info_t b, unsigned full)
{
    unsigned mv=b.mv;
    if (!battery_full_valid(full)) return (battery_capacity(mv)+50)/100;
    if (mv>=full) {
        unsigned pct=100+(mv-full+4)/8;
        return pct>UINT8_MAX ? UINT8_MAX : pct;
    }
    if (full>4150 && mv>4100)
        mv=4100+(mv-4100)*50/(full-4100);
    unsigned mark=battery_gauge_weight(full);
    unsigned pct=(battery_gauge_weight(mv)*100+mark/2)/mark;
    return pct<100 ? pct : 99;
}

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
    } else {
        f->q4=(7u*f->q4+16u*b->sample+4u)/8u;
    }
    b->mv=(f->q4+8u)/16u;
    b->pct=battery_display_pct(*b,0);
}
#endif
