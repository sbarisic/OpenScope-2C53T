/*
 * OpenScope 2C53T - buzzer tone from TMR11 CH1 on PB9. See buzzer_pwm.h.
 */
#include "buzzer_pwm.h"

#ifndef EMULATOR_BUILD
#include "at32f403a_407.h"

/* TMR11 base 0x40015400; offsets as TMR13's in scope_trigger.c. Stock writes
 * the buzzer duty to 0x40015434 (C1DT), which pins the base. */
#define TMR11_CTRL1  (*(volatile uint32_t *)0x40015400)  /* CEN bit0, PRBEN bit7 */
#define TMR11_SWEVT  (*(volatile uint32_t *)0x40015414)  /* OVFSWTR bit0 */
#define TMR11_CM1    (*(volatile uint32_t *)0x40015418)  /* C1OCTRL[6:4], C1OBEN bit3 */
#define TMR11_CCTRL  (*(volatile uint32_t *)0x40015420)  /* C1EN bit0, C1P bit1 */
#define TMR11_DIV    (*(volatile uint32_t *)0x40015428)  /* prescaler */
#define TMR11_PR     (*(volatile uint32_t *)0x4001542C)  /* period */
#define TMR11_C1DT   (*(volatile uint32_t *)0x40015434)  /* CH1 compare */

#define TMR11_OCM_PWM1  0x60u    /* C1OCTRL = 0b110: high while CNT < C1DT */
#define TMR11_OC_BUF    0x08u    /* C1DT buffered: retunes land on a period edge */
#define TMR11_PR_BUF    0x80u    /* period buffered, likewise */
#define BUZZER_COUNT_HZ 1000000u
#endif

static volatile unsigned remaining;
static volatile uint32_t samples, late, cycles;
#ifndef EMULATOR_BUILD
static uint32_t tone_div;
#endif
static uint32_t s_hz;
static uint32_t s_duty;
static uint8_t  s_ready;

void buzzer_pwm_init(void)
{
#ifndef EMULATOR_BUILD
    crm_periph_clock_enable(CRM_TMR11_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);

    /* The timer clock is APB2's, doubled when APB2 is divided (it is /2 at
     * 240 MHz SYSCLK, so TMR11 counts at 240 MHz before the prescaler). */
    crm_clocks_freq_type clk;
    crm_clocks_freq_get(&clk);
    uint32_t tmr_clk = clk.apb2_freq;
    if (CRM->cfg_bit.apb2div >= 4u)
        tmr_clk *= 2u;

    tone_div = tmr_clk / BUZZER_COUNT_HZ - 1u;
    /* TMR6 is the sample clock only. The DAC2 generator uses TMR7.
     * With the APB1 timer multiplier the period is 30000 clocks at
     * 240 MHz, safely within this basic timer's 16 bit period. */
    crm_periph_clock_enable(CRM_TMR6_PERIPH_CLOCK, TRUE);
    TMR6->ctrl1 = 0;
    TMR6->iden = 0;
    TMR6->div = 0;
    TMR6->pr = (clk.apb1_freq * (CRM->cfg_bit.apb1div >= 4 ? 2 : 1)) / 8000 - 1;
    TMR6->swevt = 1;
    TMR6->ists = 0;
    nvic_irq_enable(TMR6_GLOBAL_IRQn, 7, 0);
    TMR11_CTRL1 = 0;
    TMR11_DIV   = tmr_clk / BUZZER_COUNT_HZ - 1u;
    TMR11_PR    = BUZZER_COUNT_HZ / 2000u - 1u;
    TMR11_C1DT  = 0;                                   /* silent */
    TMR11_CM1   = (TMR11_CM1 & ~0x7Fu) | TMR11_OCM_PWM1 | TMR11_OC_BUF;
    TMR11_CCTRL = (TMR11_CCTRL & ~0x3u) | 0x1u;        /* C1EN, active high */
    TMR11_SWEVT = 1u;                                  /* load DIV/PR now */
    TMR11_CTRL1 = TMR11_PR_BUF | 1u;

    /* PB9 = TMR11_CH1 with no remap (stock sets PB8/PB9 up as AF push-pull
     * together, no IOMUX write). Done after the timer is silent, so the pin
     * goes from the GPIO LOW straight to a LOW compare output. */
    gpio_init_type cfg;
    gpio_default_para_init(&cfg);
    cfg.gpio_pins = GPIO_PINS_9;
    cfg.gpio_mode = GPIO_MODE_MUX;
    cfg.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    cfg.gpio_drive_strength = GPIO_DRIVE_STRENGTH_MODERATE;
    gpio_init(GPIOB, &cfg);
#endif
    s_hz = 0;
    s_duty = 0;
    s_ready = 1;
}

void buzzer_pwm_set(uint32_t hz, uint32_t duty_pct)
{
    if (!s_ready)
        buzzer_pwm_init();
    if (hz == 0u || duty_pct == 0u) {
        buzzer_pwm_off();
        return;
    }
    if (hz < BUZZER_HZ_MIN) hz = BUZZER_HZ_MIN;
    if (hz > BUZZER_HZ_MAX) hz = BUZZER_HZ_MAX;
    if (duty_pct > BUZZER_DUTY_MAX) duty_pct = BUZZER_DUTY_MAX;

#ifndef EMULATOR_BUILD
    uint32_t period = (BUZZER_COUNT_HZ + hz / 2u) / hz;   /* counts, rounded */
    TMR11_PR   = period - 1u;
    TMR11_C1DT = period * duty_pct / 100u;
    if (!s_hz) TMR11_SWEVT = 1;
    s_hz = (BUZZER_COUNT_HZ + period / 2u) / period;
#else
    s_hz = hz;
#endif
    s_duty = duty_pct;
}

void buzzer_pwm_off(void)
{
#ifndef EMULATOR_BUILD
    if (s_ready) {
        /* Stop the source before clearing NVIC. Load the buffered period
         * and zero compare now, even when cancelling a very low tone. */
        TMR6->iden = 0;
        TMR6->ctrl1 = 0;
        TMR6->ists = 0;
        NVIC_ClearPendingIRQ(TMR6_GLOBAL_IRQn);
        remaining = 0;
        TMR11_DIV = tone_div;
        TMR11_PR = 499;
        TMR11_C1DT = 0;
        TMR11_SWEVT = 1;
    }
#endif
    s_hz = 0;
    s_duty = 0;
}

void buzzer_pwm_get(uint32_t *hz, uint32_t *duty_pct)
{
    if (hz) *hz = s_hz;
    if (duty_pct) *duty_pct = s_duty;
}

bool buzzer_playing(void) { return remaining != 0; }
uint32_t buzzer_samples(void) { return samples; }
uint32_t buzzer_late(void) { return late; }
uint32_t buzzer_cycles(void) { return cycles; }

#ifndef EMULATOR_BUILD
/* Short original chirps share a signed PCM wavetable. Phase is Q16 cycles.
 * Rendering one sample costs a lookup and bounded integer arithmetic. No
 * allocator, flash bus access, task wakeup or RTOS call in the ISR. */
static const int8_t wave[32] = {
    0,25,49,71,90,106,117,125,127,125,117,106,90,71,49,25,
    0,-25,-49,-71,-90,-106,-117,-125,-127,-125,-117,-106,-90,-71,-49,-25
};
static uint32_t phase, total, gain, last_cycle;
static int32_t step, slide;
#ifdef GPU_GUEST
#include "../gpu/engine.h"
void arcade_pwm_start(void)
{
    if (!s_ready) buzzer_pwm_init();
    TMR11_DIV=7;
    TMR11_PR=255;
    TMR11_C1DT=128;
    TMR11_SWEVT=1;
    TMR6->cval=0;
    TMR6->ists=0;
    TMR6->iden=1;
    TMR6->ctrl1=1;
}
#endif
void TMR6_GLOBAL_IRQHandler(void)
{
    TMR6->ists = 0;
#ifdef GPU_GUEST
    TMR11_C1DT=engine_sample();
    return;
#endif
#ifdef SDR_GUEST
    extern uint8_t radio_pcm(void);
#ifdef RS3
    extern bool radio_playing(void);
    bool background=radio_playing();
    int carrier=background?radio_pcm():128;
    if(!remaining) {TMR11_C1DT=carrier;return;}
#else
    TMR11_C1DT = radio_pcm();
    return;
#endif
#endif
    if (!remaining) return;
    uint32_t now = DWT->CYCCNT;
    if (remaining != total && now-last_cycle >= 60000u) ++late;
    last_cycle = now;
    ++samples;
    unsigned env = total-remaining;
    if (remaining < env) env = remaining;
    if (env > 16) env = 16;
    int pcm = wave[(phase >> 11) & 31] * (int)(env * gain);
#if defined(RS3_RADIO)
    extern int rs_mix(int,int);
    TMR11_C1DT = rs_mix(carrier,pcm >> (background?13:12));
#else
    TMR11_C1DT = 128 + (pcm >> 12);
#endif
    phase += (uint32_t)(step >> 8);
    step += slide;
    if (!--remaining) {
#ifdef RS3_RADIO
        if(background) return;
#endif
        TMR6->iden = 0;
        TMR6->ctrl1 = 0;
        TMR11_C1DT = 0;
    }
    cycles+=DWT->CYCCNT-now;
}
#endif

void buzzer_clip(unsigned from, unsigned to, unsigned ms, unsigned volume)
{
#ifdef RS3_RADIO
    extern bool radio_playing(void);
    bool mix=radio_playing();
    if(mix) TMR6->iden=0;
    else
#endif
    buzzer_pwm_off();
#ifndef EMULATOR_BUILD
#ifdef RS3_RADIO
    if(mix && (!ms || !volume)) {TMR6->iden=1;return;}
#endif
    if (!ms || !volume) return;
    total = ms * 8;
    phase = 0;
    gain = volume * 24;
    step = (int32_t)(from * 2097);
    slide = ((int32_t)(to * 2097) - step) / (int32_t)total;
    /* 240 MHz / 8 / 256 = 117.2 kHz carrier. PB9 stays on TMR11.
     * Reset the sample counter so every first sample gets a full period. */
#ifdef RS3_RADIO
    if(mix) {remaining=total;TMR6->iden=1;return;}
#endif
    TMR11_DIV = 7;
    TMR11_PR = 255;
    TMR11_SWEVT = 1;
    remaining = total;
    TMR6->cval = 0;
    TMR6->ists = 0;
    TMR6->iden = 1;
    TMR6->ctrl1 = 1;
#else
    (void)from; (void)to; (void)ms; (void)volume;
#endif
}
