/* Included by dac_output.c. PA5 is the only output owned here. TMR7 TRGO
 * supplies DAC2, DMA2 channel 4 requests the NEXT sample on each update.
 * AT32F403A timer clock is 240 MHz (see button_scan.c). The DAC pipeline,
 * IRQ latency and settling at the connector require physical qualification. */
#include "awg_output.h"
#ifndef AW_OUTPUT_TEST
#include "fw_loader.h"
#endif
#include <string.h>
static aw_program banks[2];
aw_program *volatile aw_active=&banks[0], *volatile aw_draft=&banks[1];
aw_status aw_live;
static aw_cursor cursor, initial;
static unsigned table_n, drain, timer_count, next_n;
static volatile bool queued, retrigger, swap_wait;
static uint16_t prime;

bool aw_busy(void) { return aw_live.state!=AW_STOPPED || aw_live.edge; }

static void gate(void)
{
    dac_output_pause();
    DMA2_CHANNEL4->ctrl &= ~14u;
    DMA2->clr=0xf000u;
}

static void fail(void)
{
    gate();
    dac_output_stop();
    TMR5->ctrl1=0;
    queued=retrigger=swap_wait=false;
    aw_live.pending=0;
    aw_live.idle=0;
    aw_live.faults++;
    aw_live.state=AW_FAULT;
}

void aw_stop(void)
{
    uint32_t pm=__get_PRIMASK();
    __disable_irq();
    if (aw_busy()) {
        TMR5->ctrl1=0;
        TMR5->ists=0;
        gate();
        dac_output_stop();
        queued=retrigger=swap_wait=false;
        aw_live.pending=0;
        aw_live.idle=0;
        aw_live.state=AW_STOPPED;
    }
    __set_PRIMASK(pm);
    if (aw_live.edge) {
        if (!aw_fpga_release()) { aw_live.faults++; aw_live.state=AW_FAULT; }
        aw_live.edge=0;
    }
}

/* One primed value, followed by N values starting at index one. A cyclic
 * table therefore ends with sample zero. For DDS the two halves are
 * refilled in order and a full idle half flushes the holding register. */
static void prepare(void)
{
    cursor=initial;
    drain=cursor.done?3:0;
    expected=0x4000;
    memcpy(dac_buffer,sine_codes,sizeof dac_buffer);
    DMA2_CHANNEL4->dtcnt=table_n?table_n:256;
    DMA2_CHANNEL4->ctrl |= table_n?8u:14u;
    DMA2_CHANNEL4->ctrl_bit.chen=1;
    dac2_ctrl(DAC2_EN | DAC2_TRIG_EN | DAC2_TRIG_TMR7 | DAC2_DMA_EN);
    DAC->d2dth12r=prime;
    TMR7->cval=0;
    aw_live.step=0;
}

static void launch(void)
{
    TMR7->ctrl1_bit.tmren=1;
    aw_live.state=AW_PLAYING;
    aw_live.starts++;
}

/* Called by timers, PC0 and the manual button. All use the same busy
 * decision. Never interrupt a half-fill to rewrite a buffer it owns. */
void aw_fire(void)
{
    uint32_t pm=__get_PRIMASK();
    __disable_irq();
    if (aw_live.state==AW_ARMED) launch();
    else if (aw_live.state==AW_PLAYING) {
        if (aw_active->policy==AW_RESTART && !swap_wait) {
            if (table_n) { gate(); prepare(); launch(); aw_live.restarts++; }
            else retrigger=true;
        } else if (aw_active->policy==AW_QUEUE && !queued) {
            queued=true; aw_live.queued++;
        } else aw_live.ignored++;
    }
    __set_PRIMASK(pm);
}

/* TMR5 uses the same fixed 1 ms tick as TMR3. Counting absolute ticks
 * avoids accumulating the DMA drain and re-prime time in each interval. */
void TMR5_GLOBAL_IRQHandler(void)
{
    if (!(TMR5->ists&1)) return;
    TMR5->ists=0;
    if (!timer_count || --timer_count) return;
    if (aw_active->source==AW_PERIOD) timer_count=aw_active->interval_ms;
    else TMR5->ctrl1=0;
    aw_fire();
}

static void exchange(void)
{
    aw_program *old=aw_active;
    aw_active=aw_draft;
    aw_draft=old;
    __DMB();
}

static void refill(unsigned flags)
{
    unsigned t=DWT->CYCCNT;
    /* A table normally runs without interrupts. During a live swap, only
     * the end-of-table IRQ is enabled, so its half flag is immaterial. */
    if (table_n && swap_wait && (flags&0xa000)==0x2000) {
        gate();
        exchange();
        table_n=next_n;
        prepare();
        swap_wait=false; aw_live.pending=0;
        launch();
        return;
    }
    if (flags!=expected || aw_live.state!=AW_PLAYING) { fail(); return; }
    DMA2->clr=flags;
    if (retrigger) {
        retrigger=false;
        gate(); prepare(); launch(); aw_live.restarts++;
        return;
    }
    if (drain && !--drain) {
        gate();
        dac2_ctrl(DAC2_EN);
        DAC->d2dth12r=cursor.idle;
        aw_live.idle=cursor.idle;
        if (queued || aw_active->source>=AW_EDGE) {
            prepare();
            aw_live.state=AW_ARMED;
            if (queued) { queued=false; launch(); }
        } else aw_live.state=AW_IDLE;
        return;
    }
    expected^=0x6000;
    if (swap_wait) {
        exchange();
        aw_begin(aw_active,&cursor);
        swap_wait=false; aw_live.pending=0;
    }
    aw_live.step=cursor.index;
    aw_fill(aw_active,&cursor,dac_buffer+(flags==0x4000?0:128),128);
    if (cursor.done && !drain) drain=3;
    unsigned dt=DWT->CYCCNT-t;
    if (dt>aw_live.worst) aw_live.worst=dt;
    /* Include preemption and check hardware flags even without DWT. */
    if ((DMA2->sts&0xe000u) || dt>96u*(TMR7->pr+1)) fail();
}

const char *aw_apply(void)
{
    if (aw_live.pending) return "Change pending";
    unsigned bad;
    const char *why=aw_validate(aw_draft,&bad);
    if (why) return why;
    if (aw_live.state==AW_PLAYING) {
        if (aw_active->mode!=AW_CONT) {
            if (aw_active->source>=AW_EDGE ||
                (aw_active->mode==AW_SEQUENCE && aw_active->repeat)) return "Disarm to apply";
            aw_live.pending=1;
            return NULL;
        }
        if (aw_draft->mode!=AW_CONT || aw_active->source!=AW_MANUAL ||
            aw_draft->source!=AW_MANUAL || aw_draft->rate!=aw_active->rate)
            return "Stop for clock change";
        if (table_n) {
            next_n=aw_table(aw_draft);
            aw_begin(aw_draft,&initial);
            aw_fill(aw_draft,&initial,&prime,1);
            aw_fill(aw_draft,&initial,sine_codes,256);
            uint32_t pm=__get_PRIMASK();
            __disable_irq();
            if (aw_live.state!=AW_PLAYING) { __set_PRIMASK(pm); return "Output stopped"; }
            aw_live.pending=1;
            swap_wait=true;
            DMA2->clr=0x6000;
            DMA2_CHANNEL4->ctrl |= 2u;
            __set_PRIMASK(pm);
            return NULL;
        }
        aw_live.pending=1;
        __DMB();
        swap_wait=true;
        return NULL;
    }
    if (aw_live.state==AW_ARMED || aw_live.edge) return "Disarm to apply";
    aw_stop();
    exchange();
    return NULL;
}

const char *aw_play(void)
{
    if (aw_live.state==AW_IDLE) aw_stop();
    if (aw_busy() || gen_fsk_active() || siggen_get_config()->output_enabled ||
        fw_loader_active() || aw_library_busy()) return "GEN busy";
    unsigned bad;
    const aw_program *p=aw_active;
    const char *why=aw_validate(aw_active,&bad);
    if (why) return why;
    crm_periph_clock_enable(CRM_TMR5_PERIPH_CLOCK,TRUE);
    aw_live=(aw_status){.state=AW_ARMED};
    gate();
    TMR7->div=0;
    TMR7->pr=240000000u/aw_rate(p)-1;
    TMR7->swevt_bit.ovfswtr=1;
    aw_begin(p,&initial);
    aw_live.idle=initial.idle;
    dac2_ctrl(DAC2_EN);
    DAC->d2dth12r=initial.idle;
    table_n=aw_table(p);
    aw_fill(p,&initial,&prime,1);
    aw_fill(p,&initial,sine_codes,256);
    NVIC_SetPriority(DMA2_Channel4_5_IRQn,5);
    NVIC_EnableIRQ(DMA2_Channel4_5_IRQn);
    prepare();
    if (p->source==AW_EDGE) {
        if (!aw_fpga_arm(p)) { aw_stop(); return "Check FPGA / channel"; }
    } else if (p->source==AW_MANUAL) aw_fire();
    else {
        timer_count=p->interval_ms;
        TMR5->ctrl1=0; TMR5->div=11999; TMR5->pr=19;
        TMR5->swevt_bit.ovfswtr=1; TMR5->ists=0; TMR5->iden=1;
        NVIC_SetPriority(TMR5_GLOBAL_IRQn,6);
        NVIC_EnableIRQ(TMR5_GLOBAL_IRQn);
        TMR5->ctrl1=1;
    }
    return NULL;
}

void aw_service(void)
{
    if (aw_live.edge && (aw_live.state==AW_FAULT || !aw_fpga_poll())) {
        aw_stop();
        aw_live.state=AW_FAULT;
    }
    if (aw_live.state==AW_IDLE && aw_live.pending) {
        exchange(); aw_live.pending=0;
    }
}
