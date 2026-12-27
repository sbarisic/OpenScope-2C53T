#include <assert.h>
#include <stdio.h>
#include "battery_filter.h"

static void burst(battery_filter_t *f, unsigned raw, unsigned pins, unsigned seconds)
{
    while (seconds--) {
        uint16_t s[BAT_BURST];
        for (unsigned j=0; j<BAT_BURST; j++) s[j]=raw;
        battery_filter(f,s,pins,1);
    }
}

int main(void)
{
    const unsigned mv[] = {3680,3740,3770,3790,3820,3870,3920,3980,4060};
    const unsigned level[] = {5,15,30,40,50,60,70,80,90,100};
    for (unsigned raw=0; raw<4096; ++raw) {
        assert((raw<BAT_LOW_COUNT)==(raw*1611/1000<3300));
        unsigned band=0;
        while (band<9 && 7200*raw>=mv[band]*4096) band++;
        assert(battery_levels[band]==level[band]);
        assert(battery_bounds[band]<=raw && (band==9 || battery_bounds[band+1]>raw));
        battery_filter_t f={0};
        burst(&f,raw,BAT_IDLE,3);
        if (battery_mv(raw)>=2500 && battery_mv(raw)<=6000) {
            assert(f.info.pct==level[band] && f.info.mv==battery_mv(raw));
        } else assert(!f.info.pct && !f.info.mv);
    }
    battery_filter_t f={.info.state=BAT_PENDING};
    burst(&f,2600,BAT_IDLE,2);
    assert(!f.info.mv && f.info.state==BAT_PENDING);
    burst(&f,2412,BAT_IDLE,1);
    assert(f.info.mv==4240 && f.info.pct==100 && f.info.state==BAT_IDLE);
    uint16_t spikes[]={4095,2408,2406,2412,3800,0,2411,2414,2416};
    battery_filter(&f,spikes,BAT_CHARGING,0);
    assert(f.info.valid==7 && f.info.raw==2412 && !f.info.usb && f.info.state==BAT_IDLE);
    burst(&f,2412,BAT_CHARGING,2);
    assert(f.info.state==BAT_CHARGING);
    burst(&f,2305,BAT_DONE,80);
    assert(f.info.state==BAT_DONE && f.info.pct==100);
    burst(&f,2290,BAT_CONFLICT,60);
    assert(f.info.pct==90 && f.info.state==BAT_CONFLICT);
    burst(&f,2314,BAT_IDLE,80);
    assert(f.info.pct==90);
    burst(&f,2320,BAT_IDLE,80);
    assert(f.info.pct==100);
    burst(&f,2048,BAT_IDLE,10);
    assert(f.info.low==10);
    burst(&f,2049,BAT_IDLE,1);
    assert(!f.info.low);
    burst(&f,2048,BAT_IDLE,38);
    assert(f.info.low==38);
    uint16_t failed[]={2048,2048,2048,2048,0,0,0,0,0};
    battery_filter(&f,failed,BAT_IDLE,1);
    assert(!f.info.low && !f.info.mv && !f.info.pct);
    burst(&f,2000,BAT_CHARGING,40);
    assert(!f.info.low && f.info.pct==5);
    burst(&f,2000,BAT_IDLE,41);
    assert(f.info.low==39);
    puts("Battery: 4096 codes, startup, noise, dropouts, pins, USB and low-voltage timing passed");
}
