#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "meter_data.h"
#include "fixtures/meter_stock_frames.h"
#include "meter_filter.h"
#include "measure_schedule.h"
#include "meter_preview.h"
#include "scope_measure.h"
#include "measure_stats.h"
#include "fmt_float.h"

volatile measure_stats_t measure_stats;
static uint32_t report_cursor, filtered_seq;
static float filtered_value;
static meter_filter_t smoothing;
static const char *history_unit;
static bool gap, reading_expired;
static int history_decimals;
static uint32_t now = 400;
static uint32_t xTaskGetTickCount(void) { return now; }
static void meter_screen_invalidate(void) {}
static int hold_stable_count, meter_submode, meter_layout, meter_rel_enabled;
enum { METER_LAYOUT_CHART=1, METER_LAYOUT_STATS };
static unsigned chart_head, chart_count;
static float chart_buf[300], chart_min, chart_max, hist_min_val, hist_max_val;
static float meter_min_val, meter_max_val, meter_avg_accum, meter_avg_error, meter_rel_reference;
static unsigned seen;
static void meter_update_stats(float v) { meter_avg_accum+=v; seen++; }
static int str_decimals(const char *s) { const char *d=strchr(s,'.'); return d?(int)strlen(d+1):0; }
static bool str_is_number(const char *s) { return strpbrk(s,"0123456789") != NULL; }
#include "meter_observe.inc"

static void test_meter(void)
{
    meter_data_init();
    const uint8_t *a=STOCK_FRAMES[0].frame, *b=STOCK_FRAMES[1].frame;
    assert(!STOCK_FRAMES[0].submode && !STOCK_FRAMES[1].submode);
    meter_data_process_at(a,0,10);
    meter_data_process_at(a,0,180);
    meter_data_process_at(b,0,350);
    assert(meter_observe() && seen==3 && !meter_observe());
    meter_reading_t r;
    assert(meter_data_snapshot(&r));
    filtered_reading(&r);
    assert(!strcmp(r.display_str,STOCK_FRAMES[1].stock_text));
    assert(fabsf(meter_avg_accum+0.0828f)<1e-6f);
    meter_data_invalidate(0);
    assert(!meter_observe() && seen==3);
    meter_data_process_at(STOCK_FRAMES[0].frame,1,400);
    meter_observe();
    assert(seen==3);
    for (int i=0;i<10;i++) meter_data_process_at(a,0,500+165*i);
    now=2050;
    meter_observe();
    assert(measure_stats.lost==2 && seen==11);
    now+=3001;
    assert(meter_observe() && reading_expired && seen==11);
    assert(meter_data_snapshot(&r));
    filtered_reading(&r);
    assert(!r.valid);
    meter_filter_t s={0};
    assert(meter_filter(&s,4,4,UINT32_MAX-10)==4);
    assert(meter_filter(&s,4.0001f,4,10)==4);
    assert(meter_filter(&s,6,4,20)==6);
    assert(meter_filter(&s,-6,4,180)==-6);
    assert(meter_filter(&s,-6.0001f,4,1500)==-6.0001f);
    int changes=0;
    float last=0;
    s.valid=false;
    for (unsigned i=0;i<200;i++) {
        float v=meter_filter(&s,1+(i%2)*0.0001f,4,i*165);
        if (i && last!=v) ++changes;
        last=v;
    }
    printf("alternating 1-count input: %d / 199 visible transitions\n",changes);
    assert(changes<100);
}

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

static void test_preview(void)
{
    preview_column_t p={0};
    preview_add(&p,false,1,5,6);
    assert(!p.live.valid);
    preview_add(&p,true,1,10,6);
    preview_add(&p,true,1,20,4);
    preview_confirm(&p,1,15,4,0.1f,50);
    assert(p.live.valid);
    preview_confirm(&p,1,25,4,0.1f,50);
    assert(!p.live.valid && p.high.valid && p.high.value==6 && !p.low.valid);
    preview_confirm(&p,1,30,6,0.1f,50);
    assert(!p.high.valid);
    preview_add(&p,true,1,40,-2);
    preview_add(&p,true,1,38,10);
    assert(p.low.value==-2 && p.live.value==-2);
    preview_confirm(&p,2,100,0,0,50);
    assert(!p.live.valid && !p.low.valid);
}

int main(void)
{
    test_meter(); test_scope(); test_preview();
    puts("Measurement replay OK");
}
