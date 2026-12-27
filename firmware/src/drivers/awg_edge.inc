/* cap3_top.v GEN_EDGE uses the former packed-CAN thresholds. The resident
 * CAN application has its own image. Require both the CA02 capability and
 * the command echo before trusting PC0. No capture register is an edge. */
#include "awg_output.h"
static volatile bool gen_listening, gen_ack;
static uint8_t gen_phase;
static uint16_t gen_zero[2];
static uint32_t gen_errors;
static bool gen_overrun;

static bool edge_status(uint8_t command)
{
    uint8_t b[4];
    SPI3_CS_ASSERT();
    for (unsigned i=0;i<4;i++) b[i]=spi3_xfer(i?0:0x37);
    SPI3_CS_DEASSERT();
    if (b[1]!=0xc3 || b[2]!=0x37 || (b[3]&0xe7)!=(0xa0|command) ||
        fpga.spi3_hw_timeouts!=gen_errors) return false;
    if ((b[3]&16) && !gen_overrun) { gen_overrun=true; aw_live.missed++; }
    return true;
}

bool aw_edge_irq(void)
{
    if (!aw_live.edge) return false;
    if (gen_listening && !gen_ack) {
        gen_ack=true;
        aw_fire();
    }
    return true;
}

bool aw_fpga_arm(const aw_program *p)
{
    if (!fpga.initialized || fpga.bus_released || !fpga_acq_pause()) return false;
    uint8_t b[20];
    gen_errors=fpga.spi3_hw_timeouts;
    SPI3_CS_ASSERT();
    for (unsigned i=0;i<20;i++) b[i]=spi3_xfer(i?0xff:0x0e);
    SPI3_CS_DEASSERT();
    if (b[16]!=0xca || b[17]!=2 || b[18]!=0xd2 || b[19]!=1 ||
        gen_errors!=fpga.spi3_hw_timeouts) { fpga_acq_resume(); return false; }
    aw_live.edge=1;
    gen_zero[0]=scope_trigger_dac_last();
    gen_zero[1]=scope_trigger_ch2_last();
    gen_overrun=false;
    fpga_scope_write_reg(0x36,1);
    if (!edge_status(1)) return false;
    fpga_scope_write_reg(0x0d,0);
    fpga_scope_write_reg(0x01,7);
    /* Route both converters independently and select the slow zero bank.
     * Retain the UI ranges, coupling and probe factors. Leave RUN untouched. */
    const scope_state_t *ss=scope_state_get();
    zero_stream=true;
    fpga_set_channel_mask(3);
    for (unsigned i=0;i<2;i++) {
        const channel_state_t *ch=i?&ss->ch2:&ss->ch1;
        if (!fpga_apply_vdiv(i+1,ch->vdiv_idx) ||
            !fpga_apply_coupling(i,ch->coupling)) return false;
    }
    fpga_scope_write_reg(0x32,p->level-(p->falling?0:3));
    fpga_scope_write_reg(0x33,p->level+(p->falling?3:0));
    fpga_scope_write_reg(0x34,2*p->channel+4*p->falling);
    vTaskDelay(pdMS_TO_TICKS(100));
    if (!(GPIOC->idt&1) || !edge_status(1)) return false;
    exint_flag_clear(EXINT_LINE_0);
    NVIC_ClearPendingIRQ(EXINT0_IRQn);
    gen_ack=false;
    gen_phase=3;
    gen_listening=true;
    fpga_scope_write_reg(0x36,3);
    return edge_status(3);
}

/* Acknowledge only from the parked bus owner's task. The first edge has
 * already launched the preloaded timer, independent of this polling time. */
bool aw_fpga_poll(void)
{
    if (!gen_ack) return true;
    if (!edge_status(gen_phase)) return false;
    gen_phase^=4;
    gen_ack=false;
    fpga_scope_write_reg(0x36,gen_phase);
    return edge_status(gen_phase);
}

bool aw_fpga_release(void)
{
    gen_listening=false;
    fpga_scope_write_reg(0x36,1);
    bool ok=edge_status(1);
    zero_stream=false;
    fpga_scope_write_reg(0x01,acq_rate_idx);
    fpga_reconcile_frontend_after_arm();
    scope_trigger_dac_raw(gen_zero[0]);
    scope_trigger_ch2_raw(gen_zero[1]);
    fpga_scope_write_reg(0x36,0);
    bool released=edge_status(0);
    acq_reprime_req=true;
    fpga_acq_resume();
    return ok && released;
}
