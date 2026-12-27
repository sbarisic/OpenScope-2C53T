#include <assert.h>
#include <stdio.h>
#include "battery_filter.h"
#include "battery_profile.h"

static void fill(battery_window_t *w, unsigned raw, unsigned ref)
{
    w->count=BAT_SAMPLES;
    for (unsigned j=0; j<BAT_SAMPLES; j++) {
        w->raw[j]=raw;
        w->ref[j]=ref;
    }
}

static void burst(battery_filter_t *f, unsigned raw, unsigned ref, unsigned pins, unsigned seconds)
{
    while (seconds--) {
        battery_window_t w;
        fill(&w,raw,ref);
        battery_filter(f,&w,pins,1);
    }
}

int main(void)
{
    for (unsigned p=0;p<BP_COUNT;++p) {
        assert(bp_target(p,false)==p);
        assert(bp_target(p,true)==BP_NORMAL);
    }
    assert(bp_target(BP_COUNT,false)==BP_NORMAL);
    assert(bp_light(BP_NORMAL,60000,0)==100);
    assert(bp_light(BP_ECO,60000,0)==20);
    assert(bp_light(BP_DEEP,9999,0)==10);
    assert(bp_light(BP_DEEP,10000,0)==0);
    assert(bp_light(BP_DEEP,10001,10000)==10);
    uint32_t start=UINT32_MAX-400;
    assert(bp_light(BP_DEEP,start+9999,start)==10);
    assert(bp_light(BP_DEEP,start+10000,start)==0);
    assert(!bp_recent(1,0,false));
    assert(bp_recent(start+1999,start,true));
    assert(!bp_recent(start+2000,start,true));
    const unsigned mv[] = {3680,3740,3770,3790,3820,3870,3920,3980,4060};
    const unsigned level[] = {5,15,30,40,50,60,70,80,90,100};
    for (unsigned raw=0; raw<4096; ++raw) {
        assert((raw<BAT_LOW_COUNT)==(raw*1611/1000<3300));
        unsigned band=0, value=(raw*2400+750)/1500;
        while (band<9 && value>=mv[band]) band++;
        battery_filter_t f={0};
        burst(&f,raw,1500,BAT_IDLE,3);
        if (value>=2500 && value<=6000)
            assert(f.info.pct==level[band] && f.info.mv==value);
        else assert(!f.info.pct && !f.info.mv);
    }
    battery_filter_t f={.info.state=BAT_PENDING};
    burst(&f,2600,1500,BAT_IDLE,2);
    assert(!f.info.mv && f.info.state==BAT_PENDING);
    burst(&f,2500,1500,BAT_IDLE,1);
    assert(f.info.mv==4000 && f.info.pct==90 && f.info.state==BAT_IDLE);
    assert(f.info.supply==3277 && f.info.valid==64);
    battery_window_t w;
    fill(&w,2500,1500);
    for (unsigned i=0;i<32;++i) {
        w.raw[i]=2650;
        w.ref[i]=1590;
    }
    battery_filter(&f,&w,BAT_CHARGING,0);
    assert(f.info.sample==4000 && f.info.spread==0 && !f.info.usb && f.info.state==BAT_IDLE);
    fill(&w,2500,1500);
    w.raw[0]=100;
    w.raw[1]=4000;
    w.raw[2]=4095;
    w.ref[3]=0;
    battery_filter(&f,&w,BAT_CHARGING,0);
    assert(f.info.valid==62 && f.info.raw==2500 && f.info.sample==4000 && f.info.spread==6240);
    burst(&f,2500,1500,BAT_CHARGING,1);
    assert(f.info.state==BAT_CHARGING);
    burst(&f,2539,1500,BAT_DONE,80);
    assert(f.info.state==BAT_DONE && f.info.pct==90);
    burst(&f,2550,1500,BAT_CONFLICT,60);
    assert(f.info.pct==100 && f.info.state==BAT_CONFLICT);
    burst(&f,2534,1500,BAT_IDLE,80);
    assert(f.info.pct==100);
    burst(&f,2500,1500,BAT_IDLE,80);
    assert(f.info.pct==90);
    burst(&f,2048,1500,BAT_IDLE,10);
    assert(f.info.low==10);
    burst(&f,2049,1500,BAT_IDLE,1);
    assert(!f.info.low);
    burst(&f,2048,0,BAT_IDLE,38);
    assert(f.info.low==38 && !f.info.mv && !f.info.supply);
    fill(&w,2048,1500);
    w.count=47;
    battery_filter(&f,&w,BAT_IDLE,1);
    assert(!f.info.low && !f.info.mv && !f.info.pct);
    burst(&f,2000,1500,BAT_CHARGING,40);
    assert(!f.info.low && f.info.pct==5);
    burst(&f,2000,1500,BAT_IDLE,41);
    assert(f.info.low==39);
    puts("Battery: 4096 codes, paired reference drift, outliers, dropouts, pins and low cutoff passed");
}
