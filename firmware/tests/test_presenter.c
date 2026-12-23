#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "presenter.h"
#include "profile_record.h"

static void pacing(void)
{
    present_clock_t c;
    uint32_t t=UINT32_MAX-9000000u,n;
    present_init(&c,t);
    for (unsigned i=0;i<600;i++,t+=PRESENT_PERIOD) {
        assert(!present_step(&c,t-1,&n));
        assert(present_step(&c,t,&n) && !n);
    }
    assert(present_step(&c,t+2*PRESENT_PERIOD,&n) && n==2);
    for (unsigned i=0;i<3;i++) present_feedback(&c,5000000,true);
    assert(c.divisor==2);
    c.start+=480000000;
    present_feedback(&c,1500000,true);
    assert(c.divisor==1);
    assert(present_bucket(240001)==1 && present_bucket(0)==0);
    assert(present_bucket(13000000)==11);
    present_rect_t a={319,239,65535,65535};
    assert(present_clip(&a,240) && a.w==1 && a.h==1);
    assert(!present_clip(&a,239));
    present_view_t list={0};
    assert(present_rows(&list,3,0,1)==UINT32_MAX);
    assert(present_rows(&list,3,0,4)==18u);
    assert(present_rows(&list,3,1,7)==UINT32_MAX);
    assert(present_rows(&list,4,1,7)==UINT32_MAX);
}

static void panel(void)
{
    present_clock_t c;
    uint32_t t=UINT32_MAX-12000000u;
    present_init(&c,t);
    assert(!present_scan(&c,t,0xffff));
    assert(present_scan(&c,t,0));
    assert(!present_scan(&c,t+800000,0));
    present_init(&c,t);
    for (unsigned i=0;i<200;i++) {
        const unsigned pos=(i*240000u)%PRESENT_PERIOD;
        assert(present_scan(&c,t,(pos*344u)/PRESENT_PERIOD));
        t+=240000;
    }
    assert(c.locked && c.period>3950000 && c.period<4050000);
    assert(c.lines>=338 && c.lines<=350);
    assert(!present_scan(&c,t,230));
    uint32_t skips,deadline=c.next;
    assert(!present_step(&c,deadline+c.period/8+1,&skips) && skips==1);
    assert(present_step(&c,deadline+c.period,&skips) && skips==0);
    present_init(&c,t);
    for (unsigned i=0;i<190;++i,t+=240000u) {
        unsigned pos=(i*240000u)%4320000u;
        assert(present_scan(&c,t,pos*345u/4320000u));
        if (!c.locked) assert(c.period==PRESENT_PERIOD);
    }
    assert(c.locked && c.period>4290000u && c.period<4350000u);
}

static void pulse(void)
{
    static trace_history_t h;
    static envelope_t e;
    for (unsigned capture=0;capture<3;capture++) {
        for (unsigned ch=0;ch<2;ch++) for (unsigned x=0;x<DISPLAY_W;x++) {
            bool pulse=capture==1 && x==109 && ch==1;
            unsigned v=pulse ? 61030 : 24000;
            envelope_add(&e,ch,x,v,v);
            history_hit(&h,0,ch,x,pulse?215:0);
        }
        e.valid=true;
    }
    assert(e.bound[1][109][0]==24000 && e.bound[1][109][1]==61030);
    assert(e.bound[0][109][1]==24000);
    history_apply(&h,0,0);
    assert(history_level(&h,1,109,215)==3);
    assert(history_level(&h,0,109,215)==0);
    history_hit(&h,1,0,319,215);
    history_apply(&h,1,1);
    assert(history_level(&h,0,319,215)==3 && history_level(&h,1,109,215)==2);
    history_apply(&h,0,10);
    assert(history_level(&h,1,109,215)==0);
    assert(h.changed[109][1]==(1u<<21)); /* final fade still damages the last pixel */
    history_apply(&h,0,1);
    assert(!h.changed[109][0] && !h.changed[109][1]);
    history_hit(&h,1,0,1,127);
    history_hit(&h,1,1,1,128);
    history_apply(&h,1,0);
    assert(h.changed[1][0]==(1u<<31) && h.changed[1][1]==1);
}

static void settings(void)
{
    uint32_t page[512];
    memset(page,255,sizeof page);
    assert(profile_writable(page,512) && !profile_quality(page));
    page[4]=QUALITY_V1;
    assert(profile_writable(page,512) && !profile_quality(page));
    page[5]=~QUALITY_V1;
    assert(profile_writable(page,512) && profile_quality(page));
    for (unsigned i=4;i<512;i++) {
        page[i]^=1;
        assert(!profile_writable(page,512));
        page[i]^=1;
    }
}
int main(void)
{
    pacing(); panel(); pulse(); settings();
    puts("PASS: pacing, wrap, scan lock, trace history, envelope, settings");
}
