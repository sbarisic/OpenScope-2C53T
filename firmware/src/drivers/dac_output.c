/*
 * OpenScope 2C53T - signal generator output (GEN jack). See dac_output.h.
 */

#include "dac_output.h"
#include "at32f403a_407.h"

/* DAC control, channel 2 half (bits 16-31). Channel 1's half belongs to
 * scope_trigger.c, so every write here keeps it. */
#define DAC2_EN        (1u << 16)
#define DAC2_TRIG_EN   (1u << 18)
#define DAC2_TRIG_TMR7 (2u << 19)
#define DAC2_DMA_EN    (1u << 28)
#define DAC2_MASK      0xFFFF0000u

static uint16_t dac_buffer[DAC_BUFFER_SIZE];

/* The other half of this register is written from other tasks, so the
 * read-modify-write must not be interrupted. */
static void dac2_ctrl(uint32_t bits)
{
    uint32_t pm = __get_PRIMASK();
    __disable_irq();
    DAC->ctrl = (DAC->ctrl & ~DAC2_MASK) | bits;
    __set_PRIMASK(pm);
}

void dac_output_init(void)
{
    crm_periph_clock_enable(CRM_DMA2_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_DAC_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR7_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);

    gpio_init_type gpio_cfg;
    gpio_default_para_init(&gpio_cfg);
    gpio_cfg.gpio_pins = GPIO_PINS_5;
    gpio_cfg.gpio_mode = GPIO_MODE_ANALOG;
    gpio_init(GPIOA, &gpio_cfg);

    DMA2_CHANNEL4->ctrl  = 0;
    DMA2_CHANNEL4->paddr = (uint32_t)&DAC->d2dth12r;
    DMA2_CHANNEL4->maddr = (uint32_t)dac_buffer;
    DMA2_CHANNEL4->ctrl =
        (1u << 4)  |  /* memory to peripheral */
        (1u << 5)  |  /* circular */
        (1u << 7)  |  /* memory address increments */
        (1u << 8)  |  /* 16-bit peripheral */
        (1u << 10) |  /* 16-bit memory */
        (2u << 12);   /* high priority */

    TMR7->ctrl1 = 0;
    TMR7->ctrl2_bit.ptos = 2;   /* trigger output = update event */

    dac_output_stop();
}

void dac_output_pause(void)
{
    TMR7->ctrl1_bit.tmren = 0;
    DMA2_CHANNEL4->ctrl_bit.chen = 0;
}

void dac_output_start(uint16_t samples, uint16_t div, uint16_t pr)
{
    dac_output_pause();
    if (samples < 1u || samples > DAC_BUFFER_SIZE) return;

    DMA2_CHANNEL4->dtcnt = samples;
    DMA2_CHANNEL4->ctrl_bit.chen = 1;
    dac2_ctrl(DAC2_EN | DAC2_TRIG_EN | DAC2_TRIG_TMR7 | DAC2_DMA_EN);

    TMR7->div = div;
    TMR7->pr  = pr;
    TMR7->swevt_bit.ovfswtr = 1;    /* load div and pr now */
    TMR7->ctrl1_bit.tmren = 1;
}

void dac_output_stop(void)
{
    dac_output_pause();
    /* Without a trigger, the DAC takes a new code as soon as it is written. */
    dac2_ctrl(DAC2_EN);
    DAC->d2dth12r = 0;
}

uint16_t *dac_output_get_buffer(void)
{
    return dac_buffer;
}

#if defined(RESIDENT) && defined(CH1_STREAM) && !defined(SDR_GUEST)
#include "gen_fsk.h"
#include "signal_gen.h"
_Static_assert(DAC_BUFFER_SIZE == 256, "FSK requires two 1 ms halves");
static gen_fsk_t tx;
static uint16_t sine_codes[256];
static volatile unsigned halves, result;
static unsigned expected;
#ifdef AWG
#include "awg_output.inc"
#endif

bool gen_fsk_active(void) { return halves != 0; }
unsigned gen_fsk_result(void) { return result; }

/* AT32F403A DMA2 channel 4 uses status bits 12..15 (global, full,
 * half, error). Leave channel 5 on the shared vector untouched. */
static void finish_fsk(unsigned status)
{
    dac_output_stop();
    DMA2_CHANNEL4->ctrl &= ~14u;
    DMA2->clr = 0xf000u;
    result = status;
    halves = 0;
}

void gen_fsk_cancel(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (halves) finish_fsk(1);
    __set_PRIMASK(mask);
}

/* No RTOS calls. Each released half has 240,000 core cycles to refill.
 * Stop on missing, coalesced or erroneous transfers instead of replaying
 * a stale block. The hardware count bounds TX even if USB stops polling. */
void DMA2_Channel4_5_IRQHandler(void)
{
    unsigned flags = DMA2->sts & 0xe000u;
#ifdef AWG
    if (flags && !halves && aw_busy()) { refill(flags); return; }
#endif
    if (!flags || !halves) return;
    if (flags != expected) { finish_fsk(2); return; }
    DMA2->clr = flags;
    if (halves == 1) { finish_fsk(0); return; }
    halves--;
    expected ^= 0x6000u;
    gen_fsk_fill(&tx, dac_buffer + (flags == 0x4000u ? 0 : 128), sine_codes);
}

/* Called with task switching inhibited while acquiring the idle DAC. */
bool gen_fsk_start(const char *args)
{
#ifdef AWG
    if (aw_busy() || aw_library_busy()) return false;
#endif
    const siggen_config_t *cfg = siggen_get_config();
    if (halves || cfg->output_enabled || cfg->waveform != SIGGEN_SINE ||
        !gen_fsk_plan(&tx, args)) return false;
    siggen_fill_dac(sine_codes, 256);
    unsigned count = tx.total / 128;
    gen_fsk_fill(&tx, dac_buffer, sine_codes);
    gen_fsk_fill(&tx, dac_buffer + 128, sine_codes);
    expected = 0x4000u;
    DMA2->clr = 0xf000u;
    NVIC_ClearPendingIRQ(DMA2_Channel4_5_IRQn);
    NVIC_SetPriority(DMA2_Channel4_5_IRQn, 5);
    NVIC_EnableIRQ(DMA2_Channel4_5_IRQn);
    halves = count;
    DMA2_CHANNEL4->ctrl |= 14u;
    dac_output_start(256, 0, 1874);
    return true;
}
#endif
