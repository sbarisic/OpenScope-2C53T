/* Included only in the two-image instrument. All cache writes belong to
 * the display task. The worker sees only its immutable 1024 byte copy. */
#include "measure_schedule.h"
#include "measure_stats.h"
volatile measure_stats_t measure_stats;

typedef struct {
    uint32_t version, generation, levels_at;
    timing_clock_t clock;
    scope_measure_t amplitude, edges;
    scope_dc_t dc;
} reading_t;
static reading_t readings[2];
static TaskHandle_t timing_task;
static struct {
    uint8_t sample[FPGA_ADC_BUF_SIZE];
    uint32_t generation, version, captured;
    unsigned ch;
    float rate;
    scope_measure_t m;
    scope_freq_t result;
    uint8_t state;
} job;
enum { TIMING_FREE, TIMING_BUSY, TIMING_DONE };

static void estimate_copy(void)
{
    uint32_t start=DWT->CYCCNT;
    scope_measure_record(job.sample,sizeof job.sample,&job.m);
    scope_freq_estimate(job.sample,sizeof job.sample,job.rate,&job.result);
    measure_stats.timing_us=(DWT->CYCCNT-start)/240u;
    __atomic_store_n(&job.state,TIMING_DONE,__ATOMIC_RELEASE);
}

static void timing_worker(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        if (__atomic_load_n(&job.state,__ATOMIC_ACQUIRE)==TIMING_BUSY) estimate_copy();
    }
}

void scope_timing_init(void)
{
    /* Created after scheduler startup. Leave room for later acquisition
     * scratch and optional views. The malloc hook is fatal on this port. */
    /* A continuous dual trace can keep the display runnable indefinitely.
     * Share its time slice so timing completes during RUN as well as STOP.
     * Acquisition and input retain their higher priorities. */
    if (xPortGetFreeHeapSize()>6500 && xPortGetMinimumEverFreeHeapSize()>4096)
        xTaskCreate(timing_worker,"timing",512,NULL,uxTaskPriorityGet(NULL),&timing_task);
}

void scope_timing_reset(void)
{
    for (unsigned i=0;i<2;++i)
        readings[i]=(reading_t){.version=readings[i].version+1};
}

static bool timing_finish(uint32_t now,bool running,uint32_t gen)
{
    if (__atomic_load_n(&job.state,__ATOMIC_ACQUIRE)!=TIMING_DONE) return false;
    reading_t *r=&readings[job.ch];
    bool accept=r->version==job.version && (running ? now-job.captured<2000 : gen==job.generation);
    if (accept && job.result.why==SCOPE_FREQ_WHY_BUSY) {
        r->clock.generation=0; /* scratch held by USB, retry without spinning */
        accept=false;
    }
    if (accept) {
        r->edges=job.m;
        timing_accept(&r->clock,job.captured,job.result.hz,job.result.why==SCOPE_FREQ_WHY_FS_LOW);
        ++measure_stats.timing[job.ch];
    } else ++measure_stats.dropped;
    __atomic_store_n(&job.state,TIMING_FREE,__ATOMIC_RELEASE);
    return accept;
}

bool scope_readout_due(void)
{
    static unsigned turn;
    static scope_state_t last;
    static unsigned last_mode, last_preset;
    const scope_state_t *ss=scope_state_get();
    unsigned mode=fpga_acq_mode_active();
    bool changed=memcmp(&last,ss,offsetof(scope_state_t,cursor)) || mode!=last_mode || last_preset!=scope_strip_preset_get();
    if (changed) {
        last=*ss;
        last_mode=mode;
        last_preset=scope_strip_preset_get();
        scope_timing_reset();
    }
    uint32_t now=xTaskGetTickCount()*portTICK_PERIOD_MS, gen=fpga_acq_frame_generation();
    bool dirty=timing_finish(now,ss->running,gen) || changed;
    if (!scope_bars_shown()) return false;
    for (unsigned ch=0;ch<2;ch++) {
        reading_t *r=&readings[ch];
        if (ss->running && timing_expire(&r->clock,now)) dirty=true;
    }
    if (!fpga_data_ready() || !gen || (gen&1)) return dirty;
    fpga_record_config_t cfg=fpga_record_config();
    if (cfg.rate!=ss->timebase_idx || cfg.trigger!=ss->trigger.source ||
        cfg.level!=ss->trigger.level || cfg.edge!=ss->trigger.edge ||
        cfg.mode!=ss->trigger.mode || cfg.fine!=ss->trigger.fine ||
        cfg.mask!=((unsigned)ss->ch1.enabled+2u*ss->ch2.enabled)) return dirty;
    unsigned preset=scope_strip_preset_get();
    bool want_time=!fpga_acq_record_peak() &&
        (preset==SCOPE_STRIP_BASIC || preset==SCOPE_STRIP_TIMING);
    unsigned first=turn;
    for (unsigned i=0;i<2;i++) {
        unsigned ch=first^i;
        const channel_state_t *c=ch?&ss->ch2:&ss->ch1;
        if (!c->enabled || cfg.range[ch]!=c->vdiv_idx || cfg.coupling[ch]!=c->coupling ||
            cfg.probe[ch]!=c->probe) continue;
        reading_t *r=&readings[ch];
        const volatile uint8_t *buf=ch ? fpga_get_ch2_buf():fpga_get_ch1_buf();
        if (!buf) continue;
        if (gen!=r->generation && (!r->generation || !ss->running || now-r->levels_at>=60)) {
            scope_measure_t m={0};
            scope_dc_t dc={0};
            uint32_t start=DWT->CYCCNT;
            if (preset==SCOPE_STRIP_DC) {
                m.valid=scope_dc_measure(&dc,buf,fpga_acq_frac(buf),FPGA_ADC_BUF_SIZE,
                    cfg.zero[ch],(int)FPGA_ADC_OFFSET,scope_cal_volts_per_count(ch+1,cfg.range[ch]),
                    cfg.coupling[ch]==COUPLING_DC,fpga_acq_record_peak());
            } else {
            scope_measure_levels((const uint8_t *)buf,FPGA_ADC_BUF_SIZE,&m);
            scope_measure_refine((const uint8_t *)buf,(const int8_t *)fpga_acq_frac(buf),FPGA_ADC_BUF_SIZE,&m);
            }
            __DMB();
            if (gen!=fpga_acq_frame_generation()) break;
            r->generation=gen;
            r->levels_at=now;
            r->amplitude=m;
            r->dc=dc;
            measure_stats.voltage_us=(DWT->CYCCNT-start)/240u;
            measure_stats.levels[ch]++;
            dirty=true;
        }
        if (!want_time || !timing_due(&r->clock,gen,now,ss->running)) continue;
        if (__atomic_load_n(&job.state,__ATOMIC_ACQUIRE)!=TIMING_FREE) {
            measure_stats.delayed++;
            continue;
        }
        memcpy(job.sample,(const void *)buf,sizeof job.sample);
        __DMB();
        if (gen!=fpga_acq_frame_generation()) break;
        job.rate=scope_timebase_sample_rate(ss->timebase_idx);
        job.ch=ch;
        job.version=r->version;
        job.generation=r->clock.generation=gen;
        job.captured=r->clock.submitted=now;
        turn=ch^1;
        __atomic_store_n(&job.state,TIMING_BUSY,__ATOMIC_RELEASE);
        if (timing_task) xTaskNotifyGive(timing_task);
        else estimate_copy();
    }
    return dirty;
}
