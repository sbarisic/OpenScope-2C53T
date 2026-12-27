#include "scope_measure.h"
#include "measure_schedule.h"
#include <assert.h>
#include <string.h>
static void test_scope(void)
{
    timing_clock_t c={0};
    assert(timing_due(&c,2,2,true));
    c.generation=2; c.submitted=2;
    assert(!timing_due(&c,2,500,true) && !timing_due(&c,4,50,true));
    assert(timing_due(&c,4,50,false) && timing_due(&c,4,200,true));
    timing_accept(&c,UINT32_MAX-999,1000,false);
    timing_accept(&c,200,0,false);
    assert(!timing_expire(&c,999) && timing_expire(&c,1000));
    timing_accept(&c,1100,1000,false);
    timing_accept(&c,1200,0,true);
    assert(c.low && !c.hz);
    assert(!timing_expire(&c,3199));
    assert(timing_expire(&c,3200) && !c.low);
    assert(!timing_expire(&c,3201));
    static uint8_t samples[65535];
    for (unsigned i=0;i<sizeof samples;i++) samples[i]=(i*179u)^(i>>3);
    for (unsigned n=2;n<=65535;n=n<1024 ? n*2 : n==1024 ? 65535 : 65536) {
        scope_measure_t a,b;
        scope_measure_record(samples,n,&a);
        scope_measure_levels(samples,n,&b);
        assert(a.valid && a.mean==b.mean && a.ac_rms==b.ac_rms &&
               a.clipped==b.clipped && a.pp_robust==b.pp_robust && a.min==b.min &&
               a.max==b.max && a.lo_robust==b.lo_robust && a.hi_robust==b.hi_robust);
    }
    memset(samples,255,sizeof samples);
    scope_measure_t m;
    scope_measure_levels(samples,65535,&m);
    assert(m.mean==255 && m.ac_rms==0 && m.clipped);
}

int main(void) { test_scope(); }
