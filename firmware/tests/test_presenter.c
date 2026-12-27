#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "presenter.h"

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

static void busy_panel(void)
{
    /* Irregular scheduler wakes and an occasional paint during probing.
     * Exercise both short phase comparisons and longer intervals. */
    present_clock_t probe;
    uint32_t now=UINT32_MAX-9000000u, elapsed_ticks=0;
    present_init(&probe,now);
    for (unsigned i=0;i<600 && !probe.locked;i++) {
        unsigned line=(elapsed_ticks%4080000u)*345u/4080000u;
        assert(present_scan(&probe,now,line));
        unsigned step=i%49==48 ? 6000000u : 225000u+(i*971u)%30000u;
        now+=step;
        elapsed_ticks+=step;
    }
    assert(probe.locked && probe.period>4040000 && probe.period<4120000);

    present_clock_t slow;
    present_init(&slow,0);
    for (unsigned i=0;i<32 && !slow.locked;i++) {
        unsigned t=i/2*8160000u+(i%2)*480000u;
        assert(present_scan(&slow,t,((t%4080000u)*345u)/4080000u));
    }
    /* Sampling the same 40-line interval each time quantizes the
     * slope. The measured two-frame period is still exact. */
    assert(slow.locked && slow.lines==340);
    assert(slow.period==4080000u);
    uint32_t last=slow.last, deadline=slow.next;
    assert(present_observe(&slow,last+120000,240,false));
    assert(slow.suspect && slow.last==last && slow.next==deadline);
    assert(present_observe(&slow,last+240000,slow.line+20,false));
    assert(!slow.suspect && slow.last==last+240000);
    assert(present_observe(&slow,last+480000,0,true));
    assert(!present_observe(&slow,last+720000,0,true));
    present_init(&slow,0);
    assert(present_scan(&slow,0,45));
    assert(!present_scan(&slow,4080000u,45));

    /* Work hides most of each sweep. The first reading can be at any
     * phase. Include delayed samples and a DWT counter rollover. */
    for (unsigned period=3600000;period<=4560000;period+=240000) {
        for (unsigned phase=0;phase<period;phase+=period/19) {
            present_clock_t c;
            uint32_t t=UINT32_MAX-9000000u;
            present_init(&c,t);
            unsigned elapsed=phase;
            for (unsigned slot=0;slot<36 && !c.locked;slot++) {
                /* A typical 12 ms draw, then the gap before next paint.
                 * The occasional long draw crosses a second boundary. */
                for (unsigned tick=0;tick<5 && !c.locked;tick++) {
                    unsigned line=(elapsed%period)*345u/period;
                    assert(present_scan(&c,t,(uint16_t)line));
                    unsigned dt=tick ? 240000u : slot%7==3 ? 6385000u : 3005000u;
                    t+=dt;
                    elapsed+=dt;
                }
            }
            assert(c.locked && c.period>=period-period/100 && c.period<=period+period/100);
            assert(c.lines>=338 && c.lines<=352);
        }
    }
}

static void dirty_spans(void)
{
    uint8_t old[4]={30,36,117,127}, cur[4]={28,31,130,134};
    present_damage_t d=present_damage(old,cur,true,true);
    assert(d.first==28 && d.end==135 && d.gap_first==37 && d.gap_end==117);
    assert(!present_damage(old,cur,true,false).gap_end);
    assert(!present_damage(cur,cur,true,true).end);
    uint32_t seed=14641;
    for (unsigned i=0;i<100000;i++) {
        for (unsigned j=0;j<4;j++) {
            seed=seed*1664525u+1013904223u;
            old[j]=seed>>24;
            cur[j]=seed>>16;
            if (j&1) {
                if (old[j]<old[j-1]) old[j]=old[j-1];
                if (cur[j]<cur[j-1]) cur[j]=cur[j-1];
            }
        }
        d=present_damage(old,cur,i&1,i&2);
        for (unsigned y=0;y<256;y++) {
            if (y>=d.first && y<d.end && !(y>=d.gap_first && y<d.gap_end)) continue;
            if (i&1) assert((old[0]<=y && y<=old[1])==(cur[0]<=y && y<=cur[1]));
            if (i&2) assert((old[2]<=y && y<=old[3])==(cur[2]<=y && y<=cur[3]));
        }
    }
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

int main(void)
{
    pacing(); panel(); busy_panel(); dirty_spans(); pulse();
    puts("PASS: pacing, wrap, scan lock, trace history, envelope");
}
