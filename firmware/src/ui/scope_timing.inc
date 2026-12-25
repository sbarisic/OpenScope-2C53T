/* Included by scope_ui.c in the display pipeline. The display is the
 * sole owner of the pinned record and the result cache. A one-place
 * mailbox transfers an immutable 1024-byte channel to the idle worker.
 * No pointer to FPGA, CAN or shared display memory crosses this boundary. */
#include "measure_schedule.h"
#include "measure_stats.h"

typedef struct {
    timing_clock_t clock;
    scope_measure_t m;
    uint32_t key, version;
    float rate;
} timing_row_t;

static timing_row_t timing[2];
#ifdef FPGA_WATERFALL
static edge_reading_t displayed_counter;
#endif
static scope_strip_cache_t time_strip;
static TaskHandle_t timing_task;
static struct {
    uint32_t version, captured;
    float rate;
    scope_measure_t m;
    scope_freq_t result;
    uint8_t ch, state;
    uint8_t *sample;
} job;
enum { AVAILABLE, QUEUED, FINISHED };

#ifdef CH1_STREAM
static void timing_worker(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (__atomic_load_n(&job.state, __ATOMIC_ACQUIRE) != QUEUED) continue;
        uint32_t start = DWT->CYCCNT;
        scope_measure_record(job.sample, FPGA_ADC_BUF_SIZE, &job.m);
        scope_freq_estimate(job.sample, FPGA_ADC_BUF_SIZE, job.rate, &job.result);
        measure_stats.timing_us = (DWT->CYCCNT - start) / 240u;
        __atomic_store_n(&job.state, FINISHED, __ATOMIC_RELEASE);
    }
}

unsigned scope_timing_stack(void)
{
    return timing_task ? uxTaskGetStackHighWaterMark(timing_task) : 0;
}

void scope_timing_init(void)
{
    /* Lower than display (1) and acquisition. Task allocation failure
     * retains the existing synchronous estimator at a reduced cadence. */
    job.sample = pvPortMalloc(FPGA_ADC_BUF_SIZE);
    if (job.sample && xTaskCreate(timing_worker, "timing", 416, NULL,
                                 tskIDLE_PRIORITY, &timing_task) != pdPASS) {
        vPortFree(job.sample);
        job.sample = NULL;
        timing_task = NULL;
    }
}

#endif

void scope_timing_reset(void)
{
    time_strip.count[0] = time_strip.count[1] = 0;
#ifdef FPGA_WATERFALL
    displayed_counter=(edge_reading_t){0};
#endif
    for (unsigned i=0; i<2; ++i) {
        timing[i].key = 0;
        timing[i].version++;
    }
}

/* Called from the display task even when the record is unchanged, so
 * slow triggers cannot leave a stale estimate on the LCD indefinitely. */
#ifdef CH1_STREAM
bool scope_readout_due(void)
{
    static uint32_t last, shown;
    static uint8_t turn;
    static bool timing_changed;
    const scope_state_t *ss = scope_state_get();
    const uint8_t preset = scope_strip_preset_get();
    uint32_t now = xTaskGetTickCount();
    bool dirty = false;
    bool visible = scope_bars_shown();
#ifdef FPGA_WATERFALL
    if (preset==SCOPE_STRIP_COUNTER && ss->running) {
        edge_reading_t r=fpga_edge_reading();
        if (visible && (r.valid!=displayed_counter.valid ||
                        (r.valid && (r.edges!=displayed_counter.edges || r.level!=displayed_counter.level ||
                                     r.gates!=displayed_counter.gates || r.sum!=displayed_counter.sum))))
            timing_changed=true;
        displayed_counter=r;
    }
#endif
    for (unsigned ch=0; ch<2; ++ch) {
        timing_row_t *r = &timing[ch];
        const channel_state_t *c = ch ? &ss->ch2 : &ss->ch1;
        uint32_t key = 1u | (uint32_t)display_timebase()<<1 | (uint32_t)c->vdiv_idx<<9 |
            (uint32_t)c->coupling<<14 | (uint32_t)c->probe<<16 | (uint32_t)preset<<19 |
            (uint32_t)fpga_acq_mode_active()<<22 | (uint32_t)screen.paired<<25 | (uint32_t)ss->running<<26 |
            (uint32_t)c->enabled<<27 | (uint32_t)screen.peak<<28 |
            (uint32_t)(screen.id != 0)<<29 | (uint32_t)visible<<30 |
            (uint32_t)(scope_mask_state()!=MASK_PF_EMPTY)<<31;
        if (r->key != key) {
            uint32_t v = r->version+1;
            *r = (timing_row_t){ .version=v, .key=key };
            time_strip.count[ch] = 0;
            dirty = true;
        }
        if (ss->running) {
            if (timing_expire(&r->clock, now)) dirty = true;
            if (r->m.valid && now - r->clock.captured >= 2000u) {
                r->m = (scope_measure_t){0};
                dirty = true;
            }
        }
    }

    uint8_t state = __atomic_load_n(&job.state, __ATOMIC_ACQUIRE);
    if (state == FINISHED) {
        timing_row_t *r = &timing[job.ch];
        if (r->version == job.version &&
            (!ss->running || now-job.captured < 2000u)) {
            r->m = job.m;
            r->rate = job.rate;
            timing_accept(&r->clock, job.captured, job.result.hz,
                          job.result.why == SCOPE_FREQ_WHY_FS_LOW);
            if (!job.ch) {
                display_stats.timing_rate=(uint32_t)job.rate;
                display_stats.timing_hz=(uint32_t)(job.result.hz+0.5f);
            }
            ++measure_stats.timing[job.ch];
            /* Combine two channel completions on the next strip paint
             * unless an unsafe frequency or the frozen record is ready. */
            timing_changed = true;
            if (r->clock.low || !ss->running) dirty = true;
        } else ++measure_stats.dropped;
        __atomic_store_n(&job.state, AVAILABLE, __ATOMIC_RELEASE);
        state = AVAILABLE;
    }
    if (!visible) return false;
    if (timing_task && screen.id && !screen.peak &&
        (preset == SCOPE_STRIP_BASIC || preset == SCOPE_STRIP_TIMING)) {
        for (unsigned i=0; i<2; i++) {
            unsigned ch = turn ^ i;
            timing_row_t *r = &timing[ch];
            if (!(ch ? ss->ch2.enabled : ss->ch1.enabled) ||
                !timing_due(&r->clock, screen.id, now, ss->running)) continue;
            if (state != AVAILABLE) { ++measure_stats.delayed; break; }
            uint32_t captured = screen.ticks[0];
            if (ss->running && now-captured >= 2000u) break;
            job.version = r->version;
            job.captured = captured;
            job.ch = ch;
            job.rate = scope_timebase_sample_rate(display_timebase());
            const uint8_t *src=screen.sample[ch];
            if (!ch && screen.paired && ch1_pair_fast(src)) {
                src=screen.combined+CH1_PAIR_SIZE/4;
                job.rate*=2;
            }
            memcpy(job.sample, src, FPGA_ADC_BUF_SIZE);
            r->clock.submitted = now;
            r->clock.generation = screen.id;
            turn = ch ^ 1;
            __atomic_store_n(&job.state, QUEUED, __ATOMIC_RELEASE);
            xTaskNotifyGive(timing_task);
            break;
        }
    }
    uint32_t interval = !timing_task ? 250u : 60u;
    if (dirty || ((timing_changed || (shown != screen.id &&
                  (preset != SCOPE_STRIP_TIMING || !timing_task || screen.peak))) &&
                  (!ss->running || now-last >= interval))) {
        timing_changed = false;
        shown = screen.id;
        last = now;
        return true;
    }
    return false;
}
#endif
