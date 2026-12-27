#include <assert.h>
#include <stdio.h>
#define CH1_STREAM 1
#include "battery_filter.h"
#include "battery_research.h"
#include "battery_profile.h"
#include "battery_runtime.h"

static void check_runtime(void)
{
    battery_trend_t t={0};
    battery_info_t b={.mv=4000,.ref=1500,.state=BAT_IDLE,.pins=BAT_IDLE};
    battery_runtime_t r={0};
    unsigned cutoff=battery_ratio(BAT_LOW_COUNT,b.ref);
    /* 120 mV/h at 12.8 basis points/mV gives 460.8 mA at nominal capacity. */
    for (unsigned s=0;s<1800;s++) {
        b.sample=3900-s/30+(s%2?7:-7);
        r=runtime_step(&t,&b,0,1);
        assert(r.window_seconds==(s+1)%RUN_INTERVAL);
        if (s<59) assert(r.state==RUN_LEARNING && !r.minutes);
        else assert(r.state==RUN_ESTIMATE);
        if (s==59) assert(r.samples==2 && r.minutes && r.estimated_ma);
    }
    assert(r.minutes==250 && r.samples==RUN_HISTORY && r.estimated_ma==461 && r.usable_mah==1926);
    for (unsigned s=0;s<300;s++) {
        b.sample=3840-s/30;
        r=runtime_step(&t,&b,0,1);
    }
    assert(r.minutes==245 && t.mv[0]==3890 && r.samples==RUN_HISTORY);
    b.usb=1;
    assert(!runtime_step(&t,&b,0,1).minutes && !t.count);
    b.usb=0;
    for (unsigned i=0;i<1800;i++) {
        b.sample=3900+(i%2);
        r=runtime_step(&t,&b,0,1);
    }
    assert(r.state==RUN_UNSTEADY && !r.minutes);
    b.sample=3810;
    for (unsigned i=0;i<30;i++) r=runtime_step(&t,&b,0,1);
    assert(r.state==RUN_LEARNING && r.samples==1);
    assert(!runtime_step(&t,&b,1,1).samples && !t.count);
    for (unsigned i=0;i<40;i++) runtime_step(&t,&b,1,1);
    assert(t.count==1 && t.seconds==10);
    assert(!runtime_step(&t,&b,1,3).samples && !t.seconds);
    b.pins=BAT_CHARGING;
    assert(runtime_step(&t,&b,1,1).state==RUN_UNAVAILABLE);
    b.pins=BAT_IDLE;
    b.mv=0;
    assert(runtime_step(&t,&b,1,1).state==RUN_UNAVAILABLE);
    b.mv=3800; b.low=1;
    assert(runtime_step(&t,&b,1,1).state==RUN_UNAVAILABLE);
    uint16_t early[]={3900,3900,3900};
    assert(!runtime_fit(early,2,cutoff).minutes);
    early[1]=3901;
    assert(!runtime_fit(early,2,cutoff).minutes);
    early[1]=3899;
    assert(runtime_fit(early,2,cutoff).minutes);
    assert(!runtime_fit(early,3,cutoff).minutes);
    assert(!runtime_fit(early,2,3900).minutes);
    for (int i=0;i<60;i++) t.mv[i]=4000-(i>=30?14:0);
    assert(!runtime_fit(t.mv,60,cutoff).minutes);
    for (int i=0;i<60;i++) t.mv[i]=3850+i;
    assert(!runtime_fit(t.mv,60,cutoff).minutes);
    for (int i=0;i<60;i++) t.mv[i]=4000-i+(i%2 ? 24 : -24);
    assert(!runtime_fit(t.mv,60,cutoff).minutes);
    /* A constant rate of capacity loss across multiple nonlinear segments.
     * Each half minute consumes 12 basis points, or 432 mA equivalent. */
    unsigned mv=4100;
    for (unsigned i=0;i<60;++i) {
        while (battery_capacity(mv)>9250-12*i) --mv;
        t.mv[i]=mv;
    }
    r=runtime_fit(t.mv,60,cutoff);
    assert(r.estimated_ma>=429 && r.estimated_ma<=435);
    assert(r.minutes==340 && !runtime_fit(t.mv,60,4100).minutes);
    assert(runtime_fit(t.mv,60,3600).minutes<r.minutes);
    for (int i=0;i<60;i++) t.mv[i]=i%2 ? 6000 : 2500;
    assert(!runtime_fit(t.mv,60,cutoff).minutes);
    puts("Battery runtime: noisy ramp, ring rollover, flat, jump, charging and gaps passed");
}

static void check_archive(void)
{
    battery_log_t log={0};
    battery_minute_t p;
    battery_info_t b={.mv=3900,.sample=3900,.ref=1510,.pins=BAT_IDLE,.state=BAT_IDLE};
    assert(!battery_log_read(&log,0,&p));
    for (unsigned i=0;i<61*60;++i) {
        ++b.tick;
        b.sample=3900-i/60+(i%2 ? 4 : -4);
        battery_log_step(&log,&b,0,1);
        if (i==58) assert(!log.count);
        if (i==59) assert(battery_log_read(&log,0,&p) && p.start && p.mv==3900);
    }
    assert(log.count==60 && !battery_log_read(&log,60,&p));
    for (unsigned i=0;i<60;++i) {
        assert(battery_log_read(&log,i,&p) && p.tick==(i+2)*60);
        assert(p.mv==3899-i && !p.start && p.profile==0);
    }
    for (unsigned i=0;i<59;i++) battery_log_step(&log,&b,0,1);
    b.usb=1;
    for (unsigned i=0;i<600;++i) battery_log_step(&log,&b,0,1);
    assert(!log.seconds && log.count==60 && battery_log_read(&log,59,&p) && p.mv==3840);
    b.usb=0;
    b.sample=3760;
    for (unsigned i=0;i<30;i++) battery_log_step(&log,&b,0,1);
    battery_log_step(&log,&b,1,1);
    assert(!log.seconds);
    b.tick=65530;
    for (unsigned i=0;i<60;++i) { ++b.tick; battery_log_step(&log,&b,1,1); }
    assert(battery_log_read(&log,59,&p) && p.mv==3760 && p.tick==54 && p.start && p.profile==1);
    battery_log_step(&log,&b,1,2);
    assert(!log.continuous && !log.seconds);
    puts("Battery history: minute means, rollover, USB retention, profiles and gaps passed");
}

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
    check_runtime();
    check_archive();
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
    battery_info_t gauge={.mv=3941};
    assert(battery_display_pct(gauge,0)==81 && battery_display_pct(gauge,3941)==100);
    assert(battery_capacity(3700)==4100 && battery_capacity(3750)==5430);
    assert(battery_capacity(3922)==7862 && battery_capacity(6000)==10000);
    gauge.mv=3922;
    assert(battery_display_pct(gauge,4016)==90);
    assert(battery_display_pct(gauge,3739)==79 && battery_display_pct(gauge,4501)==79);
    /* Replay the Normal-load mark, including the projected end of run. */
    gauge.mv=3727;
    assert(battery_display_pct(gauge,4016)==50);
    gauge.mv=3400;
    assert(battery_display_pct(gauge,4016)==12);
    gauge.mv=3301;
    assert(battery_display_pct(gauge,4016)==4);
    gauge.mv=3255;
    assert(battery_display_pct(gauge,4016)==0);
    gauge.mv=4016;
    assert(battery_display_pct(gauge,4150)==90);
    gauge.mv=4021;
    assert(battery_display_pct(gauge,3941)==110 && battery_fill(110)==100);
    gauge.mv=0;
    assert(!battery_display_pct(gauge,3941));
    for (unsigned full=3740;full<=4500;full+=5) {
        unsigned previous=0;
        for (unsigned v=0;v<=6000;v++) {
            gauge.mv=v;
            unsigned p=battery_display_pct(gauge,full);
            assert(p>=previous && battery_fill(p)<=100);
            if (v<full) assert(p<100);
            if (v==full) assert(p==100);
            if (v>=full+4) assert(p>100);
            previous=p;
        }
    }
    for (unsigned raw=0; raw<4096; ++raw) {
        assert((raw<BAT_LOW_COUNT)==(raw*1611/1000<3300));
        unsigned value=(raw*2400+750)/1500;

        battery_filter_t f={0};
        burst(&f,raw,1500,BAT_IDLE,3);
        if (value>=2500 && value<=6000)
            assert(f.info.pct==(battery_capacity(value)+50)/100 && f.info.mv==value);
        else assert(!f.info.pct && !f.info.mv);
    }
    battery_filter_t f={.info.state=BAT_PENDING};
    burst(&f,2600,1500,BAT_IDLE,2);
    assert(!f.info.mv && f.info.state==BAT_PENDING);
    burst(&f,2500,1500,BAT_IDLE,1);
    assert(f.info.mv==4000 && f.info.pct==87 && f.info.state==BAT_IDLE);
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
    assert(f.info.state==BAT_DONE && f.info.pct==95);
    burst(&f,2550,1500,BAT_CONFLICT,60);
    assert(f.info.pct==96 && f.info.state==BAT_CONFLICT);
    burst(&f,2534,1500,BAT_IDLE,80);
    assert(f.info.pct==95);
    burst(&f,2500,1500,BAT_IDLE,80);
    assert(f.info.pct==87);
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
    assert(!f.info.low && f.info.pct==3);
    burst(&f,2000,1500,BAT_IDLE,41);
    assert(f.info.low==39);
    puts("Battery: 4096 codes, paired reference drift, outliers, dropouts, pins and low cutoff passed");
}
