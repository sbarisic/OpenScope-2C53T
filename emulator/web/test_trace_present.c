/* Run the production snapshot, history and incremental trace code on the
 * simulated panel. Feed three real record buffers per presentation. */
#include "sim.h"
#include "FreeRTOS.h"
#include "task.h"
#include "at32f403a_407.h"
#include "spectrum_history.h"
#include <math.h>
#include "ui.h"
#include "scope_state.h"
#include "fpga.h"
#include "lcd.h"
#include "presenter.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

void sim_boot(void);
void sim_step(int ms);
volatile present_stats_t display_stats;
volatile uint8_t display_quality,display_trace;
volatile bool display_reverse,display_repaint;
volatile uint32_t display_input_tick;
static uint32_t fake_gen;
static uint32_t fake_time;
uint32_t __real_xTaskGetTickCount(void);
uint32_t __wrap_xTaskGetTickCount(void)
{
    return fake_gen?fake_time:__real_xTaskGetTickCount();
}
void __real_fft_process(const int16_t *,uint16_t,fft_result_t *);
void __wrap_fft_process(const int16_t *p,uint16_t n,fft_result_t *r)
{
    assert(n==1023);
    __real_fft_process(p,n,r);
    sim_dwt.CYCCNT+=2100000;
}
static uint32_t tick;
uint32_t fpga_acq_frame_tick(uint32_t gen) { return fake_gen?fake_time-((fake_gen-gen)/2)*17:tick; }
uint8_t fpga_acq_frame_rate(void) { return fpga_acq_rate_idx_get(); }
static bool staging=true;
static unsigned race;
uint32_t __real_fpga_acq_frame_generation(void);
uint32_t __wrap_fpga_acq_frame_generation(void)
{
    uint32_t gen=fake_gen?fake_gen:__real_fpga_acq_frame_generation();
    if (race) return gen+2*(race++);
    return gen;
}
bool fpga_has_staging(void) { return staging; }
void display_scope_source(uint32_t src) { assert(src && !(src&1)); }
void lcd_dma_drain(void) {}

static uint16_t reference[240][320];
static void present(void)
{
    assert(display_snapshot());
    draw_scope_live_frame();
}

static void record(unsigned v)
{
    sim_step(48); tick+=48;
    memset((void *)fpga.ch1_buf,128,FPGA_ADC_BUF_SIZE);
    memset((void *)fpga.ch2_buf,128,FPGA_ADC_BUF_SIZE);
    fpga.ch1_buf[125]=(uint8_t)v;
    if (display_trace) display_history_capture();
}
static void spectrum_record(unsigned i)
{
    fake_gen+=2;
    fake_time+=17;
    for (unsigned j=0;j<FPGA_ADC_BUF_SIZE;j++) {
        double f=i%13==0?130.0:31.0;
        fpga.ch1_buf[j]=128+(int)((i%9?42:19)*sin(6.28318530718*f*j/1024));
    }
}

static void paint(void)
{
    if (scope_view==SCOPE_VIEW_FFT) draw_fft_screen();
    else if (scope_view==SCOPE_VIEW_SPLIT) draw_split_screen(0);
    else draw_waterfall_screen();
}

static void check_spectra(void)
{
    display_history_reset();
    fake_time=UINT32_MAX-400;
    fake_gen=10000;
    display_trace=0;
    scope_state_t *ss=scope_state_get();
    ss->running=true;
    current_mode=MODE_OSCILLOSCOPE;
    scope_view=SCOPE_VIEW_TIME;
    for (int v=SCOPE_VIEW_FFT;v<=SCOPE_VIEW_WATERFALL;v++) {
        spectrum_request(SPEC_VIEW);
        spectrum_service();
        assert(scope_view==v && fft_get_sample_buf());
        unsigned long patch=0,all=0;
        for (unsigned i=0;i<180;i++) {
            if (i==32) spectrum_request(SPEC_WINDOW);
            if (i==49) spectrum_request(SPEC_IN);
            if (i==59) spectrum_request(SPEC_AUTO);
            if (i==75) spectrum_request(SPEC_OUT);
            if (i==90) spectrum_request(SPEC_UP);
            if (i==100) spectrum_request(SPEC_DOWN);
            if (v==SCOPE_VIEW_WATERFALL && i==12) spectrum_request(SPEC_SPAN);
            spectrum_service();
            if (i==115) fake_time+=320;
            spectrum_record(i);
            assert(display_snapshot());
            uint32_t px=lcd_stat_px;
            paint();
            patch+=lcd_stat_px-px;
            memcpy(reference,sim_panel,sizeof reference);
            spectrum_invalidate();
            unsigned count=display_stats.analyses;
            px=lcd_stat_px;
            paint();
            all+=lcd_stat_px-px;
            assert(count==display_stats.analyses);
            if (memcmp(reference,sim_panel,sizeof reference)) {
                for (int y=0;y<240;y++) for (int x=0;x<320;x++)
                    if (reference[y][x]!=sim_panel[y][x]) {
                        fprintf(stderr,"view=%d frame=%u (%d,%d) %04x != %04x\n",
                                v,i,x,y,reference[y][x],sim_panel[y][x]);
                        assert(0);
                    }
            }
        }
        printf("view %d differential %lu vs %lu writes\n",v,patch,all);
        assert(patch<all);
        ss->running=false;
        spectrum_service();
        fake_time+=2000;
        paint();
        assert(!memcmp(reference,sim_panel,sizeof reference));
        ss->running=true;
        spectrum_service();
        unsigned extra=display_stats.extra;
        spectrum_record(13);
        assert(!spectrum_spare(sim_dwt.CYCCNT+100000));
        unsigned deadline=sim_dwt.CYCCNT+4000000;
        assert(spectrum_spare(deadline));
        spectrum_extra(deadline);
        assert(!spectrum_spare(deadline));
        assert(!spectrum_spare(deadline+500)); /* phase correction, same slot */
        assert(display_stats.extra==extra+1);
        assert(!memcmp(reference,sim_panel,sizeof reference));
        unsigned count=display_stats.analyses;
        assert(display_snapshot());
        paint();
        assert(display_stats.analyses==count);
    }
    assert(display_stats.gaps && display_stats.rows && waterfall_seconds==5);
    for (unsigned i=0;i<4;i++) {
        const unsigned expected[]={10,1,2,5};
        spectrum_request(SPEC_SPAN);
        spectrum_service();
        assert(waterfall_seconds==expected[i]);
        spectrum_record(4);
        assert(display_snapshot());
        paint();
    }
    /* Force ownership loss. Never draw into a CAN acquisition bank. */
    uint8_t *can=shared_mem_acquire(SHMEM_OWNER_CAN);
    memset(can,0x55,SHMEM_POOL_SIZE);
    spectrum_request(SPEC_WINDOW);
    spectrum_service();
    paint();
    for (unsigned i=0;i<SHMEM_POOL_SIZE;i++) assert(can[i]==0x55);
    shared_mem_release_can();
    spectrum_service();
    paint();
    assert(fft_get_sample_buf());
    spectrum_request(SPEC_VIEW);
    spectrum_service();
    assert(scope_view==SCOPE_VIEW_XY && !fft_get_sample_buf());
    spectrum_request(SPEC_VIEW);
    spectrum_service();
    assert(scope_view==SCOPE_VIEW_TIME);
    assert(shared_mem_acquire(SHMEM_OWNER_CAN));
    assert(spectrum_request(SPEC_SET_VIEW+SCOPE_VIEW_FFT));
    spectrum_service();
    assert(scope_view==SCOPE_VIEW_TIME && shared_mem_owner()==SHMEM_OWNER_CAN);
    shared_mem_release_can();
    assert(spectrum_request(SPEC_SET_VIEW+SCOPE_VIEW_WATERFALL));
    assert(spectrum_request(SPEC_SET_WINDOW+FFT_WINDOW_HAMMING));
    assert(spectrum_request(SPEC_SET_SPAN+3));
    spectrum_service();
    assert(scope_view==SCOPE_VIEW_WATERFALL && waterfall_seconds==10);
    assert(fft_get_config()->window==FFT_WINDOW_HAMMING);
    assert(spectrum_request(SPEC_SET_VIEW+SCOPE_VIEW_SPLIT));
    current_mode=MODE_MULTIMETER;
    spectrum_service();
    assert(scope_view==SCOPE_VIEW_WATERFALL);
    current_mode=MODE_OSCILLOSCOPE;
    assert(spectrum_request(SPEC_SET_VIEW+SCOPE_VIEW_TIME));
    spectrum_service();
    assert(scope_view==SCOPE_VIEW_TIME);
}
int main(void)
{
    sim_boot();
    sim_step(2500);
    scope_state_t *ss=scope_state_get();
    ss->soft_trigger=false;
    ss->graticule=GRATICULE_TRUE;
    ss->ch1.enabled=true;
    ss->ch2.enabled=true;
    record(128);
    present();
    uint32_t px=lcd_stat_px;
    draw_scope_live_frame();
    assert(lcd_stat_px==px);
    staging=false;
    assert(!display_snapshot());
    staging=true;
    record(99);
    race=1;
    assert(!display_snapshot() && !display_capture_id());
    assert(display_stats.retries==2);
    race=0;
    present();
    assert(display_capture_id()==fpga_acq_frame_generation());
    /* Pan the same STOP record in both directions. The original impulse
     * must return to the same pixel without another acquisition. */
    ss->running=false;
    uint32_t frozen=display_capture_id();
    uint8_t captured=display_timebase(), configured=ss->timebase_idx;
    ss->timebase_idx=(captured+1)%TIMEBASE_COUNT;
    assert(display_timebase()==captured);
    ss->timebase_idx=configured;
    memcpy(reference,sim_panel,sizeof reference);
    scope_pan(100,-12,false);
    present();
    assert(display_capture_id()==frozen);
    assert(memcmp(reference,sim_panel,sizeof reference));
    scope_pan(1000,0,false);
    present();
    assert(scope_ui_soft_trigger_offset(fpga_get_ch1_buf())==704);
    scope_pan(0,0,true);
    present();
    assert(!memcmp(reference,sim_panel,sizeof reference));
    ss->running=true;
    unsigned long patch=0,all=0;
    for (unsigned i=0;i<100;i++) {
        record((i*119u)&255);
        display_reverse=i&1;
        px=lcd_stat_px;
        present();
        patch+=lcd_stat_px-px;
        memcpy(reference,sim_panel,sizeof reference);
        display_invalidate();
        px=lcd_stat_px;
        draw_scope_live_frame();
        all+=lcd_stat_px-px;
        assert(!memcmp(reference,sim_panel,sizeof reference));
    }
    assert(all && patch<all/10);
    for (unsigned i=0;i<12;i++) {
        record(0);
        for (unsigned x=0;x<FPGA_ADC_BUF_SIZE;x++) {
            fpga.ch1_buf[x]=((x+i)&1)?255:0;
            fpga.ch2_buf[x]=(uint8_t)(x*i*17);
        }
        display_reverse=i&1;
        present();
        memcpy(reference,sim_panel,sizeof reference);
        display_invalidate();
        draw_scope_live_frame();
        assert(!memcmp(reference,sim_panel,sizeof reference));
    }
    for (unsigned mode=0;mode<3;mode++) {
        display_history_reset();
        display_trace=mode;
        record(128);
        present();
        memcpy(reference,sim_panel,sizeof reference);
        record(128); record(196); record(128);
        present();
        int changed=0;
        for (unsigned y=18;y<100;y++)
            if (reference[y][125]!=sim_panel[y][125]) ++changed;
        printf("mode=%u pulse column changed=%d\n",mode,changed);
        assert((mode==0)==(changed==0));
    }
    display_history_reset();
    display_trace=TRACE_PERSIST;
    record(128); present();
    patch=all=0;
    for (unsigned i=0;i<80;i++) {
        display_quality=(i/20)&1;
        record(i%10==0?196:128);
        record(128);
        px=lcd_stat_px;
        present();
        patch+=lcd_stat_px-px;
        memcpy(reference,sim_panel,sizeof reference);
        display_invalidate();
        px=lcd_stat_px;
        draw_scope_live_frame();
        all+=lcd_stat_px-px;
        assert(!memcmp(reference,sim_panel,sizeof reference));
    }
    printf("Persistence sparse %lu vs %lu writes\n",patch,all);
    assert(patch<all/8);
    printf("PASS 100 differential traces (%lu vs %lu writes), pulse retention\n",patch,all);
    check_spectra();
    return 0;
}
