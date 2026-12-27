/* Exercise the exact ownership and IRQ transitions with mock registers.
 * Actual timer/DAC phasing is an analog bench check. */
#include <assert.h>
#include <stdio.h>
#include "awg_output.h"
#define AW_OUTPUT_TEST
typedef struct {
    uint32_t ctrl,dtcnt,cval,pr,div,ctrl1,clr,sts,ists,iden,d2dth12r,CYCCNT;
    struct { unsigned tmren,chen,ovfswtr; } ctrl1_bit,ctrl_bit,swevt_bit;
} fake;
static fake timer,clock5,dma,irq_regs,dac,watch;
#define TMR7 (&timer)
#define TMR5 (&clock5)
#define DMA2_CHANNEL4 (&dma)
#define DMA2 (&irq_regs)
#define DAC (&dac)
#define DWT (&watch)
#define DAC2_EN 1
#define DAC2_TRIG_EN 2
#define DAC2_TRIG_TMR7 4
#define DAC2_DMA_EN 8
#define __get_PRIMASK() 0
#define __disable_irq() ((void)0)
#define __set_PRIMASK(x) ((void)x)
#define __DMB() ((void)0)
#define NVIC_SetPriority(a,b) ((void)0)
#define NVIC_EnableIRQ(a) ((void)0)
#define crm_periph_clock_enable(a,b) ((void)0)
static uint16_t dac_buffer[256],sine_codes[256];
static unsigned expected;
static void dac_output_pause(void) {timer.ctrl1_bit.tmren=dma.ctrl_bit.chen=0;}
static void dac_output_stop(void) {dac_output_pause();dac.d2dth12r=0;}
static void dac2_ctrl(uint32_t bits) {dac.ctrl=bits;}
static bool fsk,arm;
static struct {bool output_enabled;} cfg;
#define siggen_get_config() (&cfg)
bool aw_library_busy(void) {return false;}
static bool gen_fsk_active(void) {return fsk;}
static bool fw_loader_active(void) {return false;}
bool aw_fpga_arm(const aw_program *p) {(void)p;aw_live.edge=arm;return arm;}
bool aw_fpga_release(void) {arm=false;return true;}
bool aw_fpga_poll(void) {return true;}
#include "awg_output.inc"
static void tick(void) {clock5.ists=1; TMR5_GLOBAL_IRQHandler();}
int main(void)
{
    aw_default(aw_active);
    fsk=true; assert(aw_play()); fsk=false;
    cfg.output_enabled=true;assert(aw_play());cfg.output_enabled=false;
    assert(!aw_play() && table_n==250 && aw_live.starts==1);
    *aw_draft=*aw_active; aw_draft->step->mhz=1000100;
    assert(!aw_apply() && aw_live.pending);
    refill(0x6000);
    assert(!table_n && aw_active->step->mhz==1000100 && !aw_live.pending);
    refill(0x4000); refill(0x2000); assert(aw_live.state==AW_PLAYING);
    refill(0x6000); assert(aw_live.state==AW_FAULT && !timer.ctrl1_bit.tmren);
    aw_stop();
    for (unsigned k=0;k<3;k++) {
        aw_default(aw_active);
        aw_active->mode=AW_SINGLE; aw_active->source=AW_PERIOD;
        aw_active->interval_ms=2; aw_active->policy=k;
        assert(!aw_play() && !aw_live.starts);
        tick(); assert(!aw_live.starts);tick();assert(aw_live.starts==1);
        aw_fire();
        if (k==AW_QUEUE) {aw_fire();assert(aw_live.queued && aw_live.ignored);}
        if (k==AW_IGNORE) assert(aw_live.ignored);
        for (int i=0;i<4;i++) if (aw_live.state==AW_PLAYING) refill(expected);
        if (k==AW_RESTART) assert(aw_live.restarts==1);
        if (k==AW_QUEUE) assert(aw_live.starts==2);
        aw_stop();
        tick();aw_fire();assert(!aw_busy());
    }
    aw_default(aw_active); aw_active->source=AW_EDGE;
    assert(aw_play() && !aw_busy());arm=true;
    assert(!aw_play() && aw_live.state==AW_ARMED);
    aw_fire(); assert(aw_live.state==AW_PLAYING); aw_stop(); assert(!arm);
    aw_default(aw_active);aw_active->mode=AW_SINGLE;
    aw_active->source=AW_DELAY;aw_active->interval_ms=1;
    assert(!aw_play()); tick();assert(aw_live.starts==1);
    *aw_draft=*aw_active;aw_draft->step->length=100;
    assert(!aw_apply());
    for (int i=0;i<3;i++) refill(expected);
    assert(aw_live.state==AW_IDLE);
    aw_service();assert(aw_active->step->length==100 && !aw_live.pending);
    aw_stop();assert(!aw_busy() && !dac.d2dth12r);
    puts("PASS AWG output");
}
