/* Part of scope_ui.c. The display task alone writes this state and owns
 * the FFT pool. Input can enqueue changes without touching the transform. */
#include "spectrum_history.h"
#ifdef FPGA_WATERFALL
#include "waterfall_capture.h"
#endif

typedef struct {
    uint16_t color,trail_color;
    uint8_t bar,trail,hold,pad;
} bar_t;
typedef struct {
    peak_history_t peaks;
    bar_t bars[SPEC_W];
    fft_overlay_t overlays[FFT_OVL_MAX];
    uint8_t wave[SPEC_W],n;
    char header[40];
    float range;
} spectrum_plot_t;

typedef struct {
    wf_clock_t wf;
    scope_strip_cache_t strip;
    uint8_t palette[256],shown[TRACE_H];
    uint32_t drawn_events;
    bool palette_ready,dirty,scroll;
    uint32_t last,age,record,analyzed,reference_id,axis,hash;
    uint32_t budget,slot,backoff,misses;
    uint32_t costs[16];
    uint8_t cursor;
    uint8_t view;
    bool paused,valid,wave_valid;
    float reference;
    uint16_t top,bottom;
    fft_config_t cfg;
} spectrum_work_t;

_Static_assert(sizeof(spectrum_plot_t)<=SHMEM_FFT_WATERFALL_SIZE,"spectrum tail");
_Static_assert(sizeof(wf_pixels_t)==SHMEM_FFT_WATERFALL_SIZE,"Waterfall tail");
_Static_assert(FFT_INPUT_CAPACITY>=FPGA_ADC_BUF_SIZE,"live record");
_Static_assert(FFT_INPUT_CAPACITY*2+sizeof(spectrum_work_t)<=FFT_SIZE*2,"live workspace");
_Static_assert((FFT_INPUT_CAPACITY*2)%_Alignof(spectrum_work_t)==0,"live alignment");
_Static_assert(_Alignof(spectrum_plot_t)<=4,"tail alignment");

static spectrum_work_t *sw;
static spectrum_plot_t *plot;
static uint32_t spectrum_owner;
static bool auto_requested;
static volatile uint8_t request_in,request_out;
static uint8_t requests[16];
uint8_t waterfall_seconds=2;

bool spectrum_request(unsigned op)
{
    /* Serialized key dispatch. The display task consumes a bounded batch. */
    unsigned next=(request_in+1)%sizeof requests;
    if (next==request_out) return false;
    requests[request_in]=op;
    __DMB();
    request_in=next;
    return true;
}

static bool spectral_view(void)
{
    return current_mode==MODE_OSCILLOSCOPE && scope_view>=SCOPE_VIEW_FFT &&
           scope_view<=SCOPE_VIEW_WATERFALL;
}

static bool spectrum_owned(void)
{
    return sw && spectrum_owner==shared_mem_transition_count() &&
           shared_mem_get(SHMEM_OWNER_FFT);
}

static scope_strip_cache_t *spectrum_strip(void)
{
    return spectral_view() && spectrum_owned() && sw->valid ? &sw->strip:NULL;
}

void spectrum_invalidate(void)
{
    if (!spectrum_owned()) return;
    sw->strip.count[0]=sw->strip.count[1]=0;
    sw->valid=sw->wave_valid=false;
    sw->scroll=true;
}

/* Advance by running time only. Events within eight commits have exact
 * handover timestamps. For older missing commits mark uncertainty. */
static void spectrum_advance(uint32_t tick,bool acquired,bool analyzed)
{
    uint32_t dt=tick-sw->last;
    if ((int32_t)dt<0) dt=0;
    else sw->last=tick;
    if (sw->paused) dt=0;
    sw->age+=dt;
    if (scope_view!=SCOPE_VIEW_WATERFALL) return;
    wf_clock_t *w=&sw->wf;
    uint32_t before=w->events,gaps=w->gaps,unknown=w->unknown,base=w->base;
    unsigned pixel=w->started?wf_row_end(w,&w->row[w->head],SCOPE_H):0;
    wf_advance(w,dt,acquired,analyzed);
    unsigned count=w->events-before;
    if (w->base!=base || pixel!=wf_row_end(w,&w->row[w->head],SCOPE_H))
        sw->scroll=true;
    if (count) {
        display_stats.rows+=count;
        display_stats.gaps+=w->gaps-gaps;
        display_stats.unknown+=w->unknown-unknown;
    }
}

void spectrum_service(void)
{
    unsigned until=request_in;
    __DMB();
    if (until!=request_out) lcd_dma_drain();
    while (request_out!=until) {
        unsigned op=requests[request_out];
        request_out=(request_out+1)%sizeof requests;
        if (current_mode!=MODE_OSCILLOSCOPE) continue;
        scope_view_t target=scope_view;
        bool select=op==SPEC_VIEW || (op>=SPEC_SET_VIEW && op<SPEC_SET_VIEW+SCOPE_VIEW_COUNT);
        if (select) {
            target=op==SPEC_VIEW ? ((unsigned)scope_view+1u)%SCOPE_VIEW_COUNT : op-SPEC_SET_VIEW;
            auto_requested=false;
            display_history_reset();
        }
        if (target<SCOPE_VIEW_FFT || target>SCOPE_VIEW_WATERFALL) {
            if (select) scope_view=target;
            continue;
        }
        if (!fft_is_initialized() || !shared_mem_get(SHMEM_OWNER_FFT)) {
            fft_config_t cfg={.window=FFT_WINDOW_HANNING,.db_range=80,
                .peak_count=4,.zoom_start_bin=1,.zoom_end_bin=FFT_BINS-1};
            fft_init(&cfg);
        }
        if (!fft_get_sample_buf()) {
            scope_show_popup("FFT memory busy");
            continue;
        }
        /* Publish the target only after FFT storage is available. */
        if (select && current_mode==MODE_OSCILLOSCOPE) scope_view=target;
        if (op>=SPEC_SET_WINDOW && op<SPEC_SET_WINDOW+FFT_WINDOW_COUNT)
            fft_set_window(op-SPEC_SET_WINDOW);
        if (op>=SPEC_SET_SPAN && op<SPEC_SET_SPAN+4 && scope_view==SCOPE_VIEW_WATERFALL) {
            static const uint8_t spans[]={1,2,5,10};
            waterfall_seconds=spans[op-SPEC_SET_SPAN];
        }
        switch(op) {
        case SPEC_WINDOW: fft_cycle_window(); break;
        case SPEC_AUTO: auto_requested=true; break;
        case SPEC_UP: fft_adjust_ref_level(5); break;
        case SPEC_DOWN: fft_adjust_ref_level(-5); break;
        case SPEC_IN: fft_zoom_in(); break;
        case SPEC_OUT: fft_zoom_out(); break;
        case SPEC_SPAN:
            waterfall_seconds=waterfall_seconds==1?2:waterfall_seconds==2?5:
                              waterfall_seconds==5?10:1;
            break;
        }
    }
    if (!spectral_view()) {
        sw=NULL;
        auto_requested=false;
        if (fft_is_initialized()) fft_deinit();
        return;
    }
    if (!fft_get_sample_buf()) {
        fft_config_t cfg=*fft_get_config();
        if (cfg.db_range>0) fft_init(&cfg);
    }
    if (spectrum_owned()) {
        bool paused=!scope_state_get()->running;
        if (paused!=sw->paused) {
            sw->paused=paused;
            sw->last=xTaskGetTickCount();
        }
    }
}

static void bind_spectrum(void)
{
    uint8_t *pool=shared_mem_get(SHMEM_OWNER_FFT);
    const fft_config_t *cfg=fft_get_config();
    const scope_state_t *ss=scope_state_get();
    uint32_t axis=cfg->zoom_start_bin | ((uint32_t)cfg->zoom_end_bin<<16);
    uint32_t hash=ss->ch1.vdiv_idx | (ss->ch1.coupling<<8) | (screen.rate<<12) |
                  (screen.averaged<<20) | (ss->ch1.enabled<<21) | (screen.waterfall<<26) | (screen.paired<<27) |
                  ((uint32_t)fpga_acq_mode_requested()<<22);
    bool init=!spectrum_owned();
    if (init) {
        sw=(void *)(fft_get_sample_buf()+FFT_INPUT_CAPACITY);
        plot=(void *)(pool+SHMEM_FFT_WATERFALL_OFFSET);
        spectrum_owner=shared_mem_transition_count();
    }
    if (init || sw->view!=scope_view || sw->hash!=hash || sw->axis!=axis || sw->cfg.window!=cfg->window ||
        sw->wf.span!=waterfall_seconds*1000u ||
        sw->cfg.sample_rate_hz!=cfg->sample_rate_hz) {
        /* A zoom/span change only invalidates the mapping. Preserve a
         * completed transform so average/hold cannot advance twice. */
        uint32_t reuse=(!init && sw->hash==hash && sw->cfg.window==cfg->window &&
                        sw->cfg.sample_rate_hz==cfg->sample_rate_hz)?sw->analyzed:0;
        memset(sw,0,sizeof *sw);
        sw->slot=display_stats.slots-1u;
        sw->axis=axis;
        sw->hash=hash;
        sw->view=scope_view;
        sw->cfg=*cfg;
        sw->analyzed=reuse;
        sw->last=screen.ticks[0];
        sw->paused=!ss->running;
        sw->wf.span=waterfall_seconds*1000u;
#ifdef FPGA_WATERFALL
        if (screen.waterfall)
            sw->wf.group=wf_initial_group((unsigned)cfg->sample_rate_hz,sw->wf.span,WF_HOP);
#endif
        sw->scroll=true;
        fft_ref_primed=false;
        if (scope_view!=SCOPE_VIEW_WATERFALL) plot->peaks.valid=0;
    }
}

/* Shared by scheduled paints and opportunistic, LCD-free analyses. */
static bool analyze(bool extra,float *fs)
{
    if (!screen.id || screen.peak || !fft_get_sample_buf()) {
        spectrum_invalidate();
        return false;
    }
    uint32_t start=DWT->CYCCNT;
    *fs=fft_live_rate_in_force();
    fft_set_sample_rate(*fs);
    int16_t *input=fft_get_sample_buf();
    uint16_t n=0;
    if (auto_requested) {
        auto_requested=false;
        if (fft_prepare_input(input,&n,fs)==FFT_SRC_LIVE && n)
            fft_auto_configure(input,n);
    }
    bind_spectrum();
    const fft_config_t *cfg=fft_get_config();
    const unsigned lo=cfg->zoom_start_bin,hi=cfg->zoom_end_bin;
    if (screen.id!=sw->analyzed || cfg->avg_count!=sw->cfg.avg_count ||
        cfg->max_hold!=sw->cfg.max_hold || cfg->peak_count!=sw->cfg.peak_count) {
        if (!n && fft_prepare_input(input,&n,fs)!=FFT_SRC_LIVE) return false;
        fft_process(input,n,&fft_result);
        display_stats.spectrum_rate=(uint32_t)*fs;
        display_stats.spectrum_hz=(uint32_t)(fft_result.peak_freq_hz+0.5f);
        sw->cfg=*cfg;
        sw->analyzed=screen.id;
        ++display_stats.analyses;
        if (extra) ++display_stats.extra;
    } else ++display_stats.reused;
    if (!spectral_view() || ui_modal_active || !spectrum_owned() ||
        sw->view!=scope_view || (extra && (!scope_state_get()->running ||
        request_in!=request_out || display_input_tick))) return false;
    if (sw->record!=screen.id) {
        unsigned delta=sw->record?(screen.id-sw->record)/2:1;
        display_stats.eligible+=delta;
        if (delta>1) display_stats.missed_records+=delta-1;
        if (delta>8 && sw->wf.started) {
            /* The oldest part of the interval is unobservable. */
            sw->wf.uncertain=true;
            sw->wf.row[sw->wf.head].kind=sw->wf.row[sw->wf.head].kind==WF_DATA?
                                         WF_DATA:WF_UNKNOWN;
        }
        for (unsigned i=delta>8?7:delta-1;i>0;i--) {
            spectrum_advance(screen.ticks[i],true,false);
            sw->wf.uncertain=false;
        }
        spectrum_advance(screen.ticks[0],true,true);
        sw->record=screen.id;
        const float *db=fft_result.level_db;
        if (scope_view==SCOPE_VIEW_WATERFALL) {
            const float *levels=fft_result.avg_db?fft_result.avg_db:db;
            sw->reference=fft_display_ref(cfg,levels,lo,hi);
            sw->dirty|=wf_add(&sw->wf,(void *)plot,db,lo,hi,sw->reference,cfg->db_range);
        } else {
            peak_add(&plot->peaks,sw->age,db,lo,hi);
        }
        uint32_t elapsed=DWT->CYCCNT-start;
        if (elapsed>display_stats.math_max) display_stats.math_max=elapsed;
        sw->costs[sw->cursor++ & 15u]=elapsed;
        sw->budget=0;
        for (unsigned i=0;i<16;i++)
            if (sw->costs[i]>sw->budget) sw->budget=sw->costs[i];
    }
    /* Always catch the Waterfall up to the frame clock, including on
     * frames which analyzed a new but slightly older capture. */
    if (!extra) spectrum_advance(screen.observed,false,false);
    if (!extra) display_scope_source(screen.id);
    return true;
}

bool spectrum_spare(uint32_t next)
{
    if (!spectral_view() || ui_modal_active || !spectrum_owned() ||
        request_in!=request_out || sw->view!=scope_view || sw->paused ||
        !scope_state_get()->running || !sw->budget || sw->slot==display_stats.slots ||
        sw->cfg.avg_count || sw->cfg.max_hold || display_input_tick || display_repaint)
        return false;
    if (sw->misses!=display_stats.late+display_stats.skipped) {
        sw->misses=display_stats.late+display_stats.skipped;
        sw->backoff=xTaskGetTickCount()+250;
    }
    if ((int32_t)(sw->backoff-xTaskGetTickCount())>0 && sw->backoff) return false;
    return (int32_t)(next-DWT->CYCCNT)>
           (int32_t)(sw->budget+sw->budget/8+display_stats.snapshot_cycles+240000);
}

void spectrum_extra(uint32_t next)
{
    if (fpga_acq_frame_generation()==sw->record) return;
    sw->slot=display_stats.slots;
    float fs;
    if (!display_snapshot() || !scope_state_get()->running ||
        request_in!=request_out || screen.id==sw->record || !analyze(true,&fs)) {
        ++display_stats.extra_skip;
        return;
    }
    if ((int32_t)(next-DWT->CYCCNT)<=0) {
        sw->backoff=xTaskGetTickCount()+2000;
        ++display_stats.extra_late;
    }
}
