#include "probe_comp.h"
#include <stdlib.h>
#include "adc_rail.h"

static int total(const uint8_t *x,unsigned n)
{
    unsigned sum=0;
    for (unsigned i=0;i<n;i++) sum+=x[i];
    return (int)sum;
}

static int mean(const uint8_t *x,int n)
{
    return (total(x,n)+n/2)/n;
}

probe_result_t probe_measure(const uint8_t x[PROBE_POINTS],probe_fit_t *fit)
{
    *fit=(probe_fit_t){0};
    if (!x) return PROBE_MISSING;
    int lo=255,hi=0;
    /* The first SPI lane sample may be stale at handover. */
    for (int i=1;i<PROBE_POINTS;i++) {
        if (x[i]<lo) lo=x[i];
        if (x[i]>hi) hi=x[i];
    }
    if (adc_on_rail(lo) || adc_on_rail(hi)) return PROBE_CLIP;
    if (hi-lo<32) return PROBE_MISSING;

    /* Use the mean over whole periods, so isolated overshoot cannot set
     * the trigger threshold. Require both plateaus and repeatable edges. */
    int mid=mean(x+1,4*PROBE_PERIOD), start=0;
    for (int i=25;i<=274;i++) {
        if (x[i-1]<mid && x[i]>=mid && mean(x+i-22,16)<mid-10 &&
            mean(x+i+6,16)>mid+10) { start=i; break; }
    }
    if (!start) return PROBE_UNSTABLE;
    int early=0, late=0, high=0, low=0;
    for (int i=0;i<3;i++) {
        const uint8_t *a=x+start+i*PROBE_PERIOD,*b=a+PROBE_PERIOD/2;
        int h=mean(a+80,30),l=mean(b+80,30);
        if (h-l<32 || h-l>135 || abs(h+l-2*mid)>16 ||
            mean(a+18,24)<mid+10 || mean(b+18,24)>mid-10 ||
            mean(a-12,9)>mid-10 || mean(b-12,9)<mid+10 ||
            (i && (abs(i*h-high)>8*i || abs(i*l-low)>8*i)))
            return PROBE_UNSTABLE;
        high+=h;
        low+=l;
        early+=total(a+2,7)-total(b+2,7);
        late+=total(a+80,30)-total(b+80,30);
    }
    /* Compare the two window means with no rounding before division.
     * Even full scale gives 3*7*30*255*10000 < INT32_MAX. */
    int swing=late*7;
    int excess=early*30-swing;
    *fit=(probe_fit_t){start,(low+1)/3,(high+1)/3,
        (10000*excess+(excess<0?-swing:swing)/2)/swing};
    if (fit->error_bp < -400) return PROBE_LOW;
    if (fit->error_bp > 400) return PROBE_HIGH;
    return PROBE_FLAT;
}
