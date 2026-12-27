/* Discharge trend only. No settings storage or access to the power latch. */
#pragma once
#include "battery_filter.h"
#include <string.h>

enum { RUN_INTERVAL=30, RUN_HISTORY=60, RUN_MIN=2, RUN_FULL=20, BAT_RATED_MAH=3000 };
typedef struct {
    uint16_t mv[RUN_HISTORY];
    uint32_t sum;
    battery_runtime_t result;
    uint8_t seconds, count, profile;
} battery_trend_t;

/* A configured host, even with inactive charger pins, can shift PB1.
 * Reject transitions immediately instead of waiting for pin debounce. */
static inline bool discharge_valid(const battery_info_t *b, unsigned periods)
{
    return !b->usb && b->state==BAT_IDLE && b->pins==BAT_IDLE && b->mv &&
           b->ref && !b->low && periods==1;
}

/* Model charge vs time, not mV vs time. Centering the capacity at 5000
 * bounds sum(y*y) to 1.5e9 for 60 observations. Use 64 bits for products.
 * The inferred current assumes nameplate capacity. Its scale cancels out
 * of time = usable charge / consumption. There is no current sensor. */
static inline battery_runtime_t runtime_fit(const uint16_t *mv, int n, unsigned cutoff)
{
    battery_runtime_t r={0};
    if (n<RUN_MIN || n>RUN_HISTORY || mv[n-1]<=cutoff) return r;
    int sum=0, squares=0, xx=0, fall=0, fall_mv=0;
    for (int i=0;i<n;++i) {
        int x=2*i-(n-1), y=(int)battery_capacity(mv[i])-5000;
        sum+=y;
        squares+=y*y;
        xx+=x*x;
        fall-=x*y;
        fall_mv-=x*mv[i];
    }
    /* Two complete windows give a provisional slope. Scale the minimum
     * decline with elapsed time, from 1 mV to the full 8 mV at ten minutes.
     * Two points always fit perfectly, so reject flat/rising traces too. */
    int min_mv=n<RUN_FULL ? (8*(n-1)+RUN_FULL-2)/(RUN_FULL-1) : 8;
    if (fall<=0 || 2*(n-1)*fall_mv < min_mv*xx ||
        3LL*n*fall*fall < 2LL*xx*((int64_t)n*squares-(int64_t)sum*sum)) return r;
    /* Only the longer fit has room for independent three-point means
     * at both ends of each half. Never index those windows at startup. */
    for (int start=0;n>=RUN_FULL && start<=n/2;start+=n/2) {
        int drop=0;
        for (int i=0;i<3;++i)
            drop+=mv[start+i]-mv[start+n/2-1-i];
        if (drop<6) return r;
    }
    /* x moves by two units every 30 s. Compute time before rounding
     * charge and current. Reserve the tail below the existing ADC cutoff. */
    unsigned usable=battery_capacity(mv[n-1])-battery_capacity(cutoff);
    if (!usable) return r;
    unsigned minutes=((uint64_t)usable*xx*RUN_INTERVAL+60ULL*fall)/(120ULL*fall);
    if (minutes>UINT16_MAX) return r;
    r.minutes=minutes<5 ? 5 : (minutes+2)/5*5;
    r.usable_mah=(usable*BAT_RATED_MAH+5000)/10000;
    uint64_t scale=10000ULL*RUN_INTERVAL*xx;
    r.estimated_ma=(7200ULL*BAT_RATED_MAH*fall+scale/2)/scale;
    return r;
}

static inline battery_runtime_t runtime_step(battery_trend_t *t, const battery_info_t *b,
                                              unsigned profile, unsigned periods)
{
    if (!discharge_valid(b,periods) || t->profile!=profile) {
        t->count=t->sum=t->seconds=0;
        t->profile=profile;
        t->result=(battery_runtime_t){0};
        return t->result;
    }
    t->sum+=b->sample;
    if (++t->seconds==RUN_INTERVAL) {
        uint16_t mv=(t->sum+RUN_INTERVAL/2)/RUN_INTERVAL;
        t->sum=t->seconds=0;
        if (t->count) {
            int step=(int)mv-t->mv[t->count-1];
            if (step>18 || step< -18) t->count=0;
        }
        if (t->count==RUN_HISTORY) {
            --t->count;
            memmove(t->mv,t->mv+1,t->count*sizeof t->mv[0]);
        }
        t->mv[t->count++]=mv;
        t->result=runtime_fit(t->mv,t->count,battery_ratio(BAT_LOW_COUNT,b->ref));
    }
    t->result.samples=t->count;
    t->result.window_seconds=t->seconds;
    t->result.state=t->count<RUN_MIN ? RUN_LEARNING :
                    t->result.minutes ? RUN_ESTIMATE : RUN_UNSTEADY;
    return t->result;
}
