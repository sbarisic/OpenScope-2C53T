/* 2C53T keypad. Wiring verified individually in
 * reverse_engineering/analysis_v120/button_map_confirmed.md.
 * Pair detection and column settling still need a physical check. */
#include "button_scan.h"
#include "keys.h"
#include "task.h"

static QueueHandle_t s_button_queue;
#ifndef EMULATOR_BUILD
static const button_id_t bit_to_button[15] = {
    BTN_POWER,    /* bit 0:  PC8 passive */
    BTN_AUTO,     /* bit 1:  PE2 + PC10 */
    BTN_CH1,      /* bit 2:  PC5 + PC10 */
    BTN_MOVE,     /* bit 3:  PB0 + PA8 */
    BTN_SELECT,   /* bit 4:  PC5 + PA8 */
    BTN_TRIGGER,  /* bit 5:  PA7 + PA8 */
    BTN_PRM,      /* bit 6:  PB7 passive (active HIGH, pull-down) */
    BTN_CH2,      /* bit 7:  PA7 + PE3 */
    BTN_SAVE,     /* bit 8:  PB0 + PE3 */
    BTN_MENU,     /* bit 9:  PE2 + PE3 */
    BTN_UP,       /* bit 10: PC13 passive */
    BTN_DOWN,     /* bit 11: PC5 + PE3 */
    BTN_LEFT,     /* bit 12: PA7 + PC10 */
    BTN_RIGHT,    /* bit 13: PE2 + PA8 */
    BTN_OK,       /* bit 14: PB0 + PC10 (PLAY/PAUSE = OK in our UI) */
};
#endif
static key_repeat_t keys;
static volatile uint16_t raw_state;

volatile uint32_t key_scans, key_max_cycles, key_losses;

static void pin_input_pullup(gpio_type *port, uint16_t pin) {
    gpio_init_type cfg;
    gpio_default_para_init(&cfg);
    cfg.gpio_pins = pin;
    cfg.gpio_mode = GPIO_MODE_INPUT;
    cfg.gpio_pull = GPIO_PULL_UP;
    gpio_init(port, &cfg);
}

static void pin_input_pulldown(gpio_type *port, uint16_t pin) {
    gpio_init_type cfg;
    gpio_default_para_init(&cfg);
    cfg.gpio_pins = pin;
    cfg.gpio_mode = GPIO_MODE_INPUT;
    cfg.gpio_pull = GPIO_PULL_DOWN;
    gpio_init(port, &cfg);
}

/* AT32F403A GPIO open drain outputs only sink current. With ODT=1 the
 * column is high impedance. Preload it before changing mode. SCR and CLR
 * only affect the specified bit, including on PC shared with POWER and
 * the PC9 battery latch. No GPIO mode changes in the interrupt. */
static void column_init(gpio_type *port, uint16_t pin)
{
    gpio_init_type cfg;
    port->scr = pin;
    gpio_default_para_init(&cfg);
    cfg.gpio_pins = pin;
    cfg.gpio_mode = GPIO_MODE_OUTPUT;
    cfg.gpio_out_type = GPIO_OUTPUT_OPEN_DRAIN;
    cfg.gpio_drive_strength = GPIO_DRIVE_STRENGTH_MODERATE;
    gpio_init(port, &cfg);
}

#ifndef EMULATOR_BUILD
static uint8_t sample(gpio_type *port, uint16_t pin)
{
    port->clr = pin;
    /* Allow the previous column's rows to rise through their weak pulls.
     * Initial conservative delay, measure against the actual board RC. */
    for (volatile unsigned n = 0; n < 100; ++n) __NOP();
    uint8_t r = (!(GPIOA->idt & GPIO_PINS_7) ? 1u : 0u)
              | (!(GPIOC->idt & GPIO_PINS_5) ? 2u : 0u)
              | (!(GPIOB->idt & GPIO_PINS_0) ? 4u : 0u)
              | (!(GPIOE->idt & GPIO_PINS_2) ? 8u : 0u);
    port->scr = pin;
    return r;
}
#endif

void TMR3_GLOBAL_IRQHandler(void)
{
    if (!(TMR3->ists & 1u)) return;
    TMR3->ists &= ~1u;
#ifndef EMULATOR_BUILD
    uint32_t start = DWT->CYCCNT;
    uint8_t rows[3];
    rows[0] = sample(GPIOE, GPIO_PINS_3);
    rows[1] = sample(GPIOA, GPIO_PINS_8);
    rows[2] = sample(GPIOC, GPIO_PINS_10);
    uint16_t ghost;
    uint16_t raw = keys_matrix(rows, &ghost);
    /* PC8 is active low. The charge screen hands off with POWER still
     * pressed. Require release before treating it as a shutdown request. */
    static bool released;
    if (GPIOC->idt & GPIO_PINS_8) released=true;
    else if (released) raw |= KEY(BTN_POWER);
    if (GPIOB->idt & GPIO_PINS_7) raw |= KEY(BTN_PRM);
    if (!(GPIOC->idt & GPIO_PINS_13)) raw |= KEY(BTN_UP);
    enum key_rate h=NAV, v=NAV;
    if (current_mode==MODE_OSCILLOSCOPE) {
        h=scope_hpos_focus ? PAN : TIMEBASE;
        v=scope_trig_level_focus ? TRIG : RANGE;
    } else if (current_mode==MODE_MULTIMETER) h=ONCE;
#ifdef GUARDED_GUEST
    uint16_t held = keys.filter.held;
#endif
    uint16_t emit=keys_update(&keys,raw,ghost,h,v);
    uint16_t legacy=0;
    for (unsigned i=0;i<15;i++)
        if (raw & ~ghost & KEY(bit_to_button[i])) legacy |= 1u<<i;
    raw_state=legacy;
    BaseType_t wake = pdFALSE;
    if (s_button_queue) {
        for (unsigned i=1;i<=BTN_POWER;i++) {
            button_id_t b=(button_id_t)i;
#ifdef GUARDED_GUEST
            /* The private queue tags repeat events, not fresh presses. */
            if (held & KEY(i)) b = (button_id_t)(i | 0x40u);
#endif
            if ((emit & KEY(i)) && xQueueSendFromISR(s_button_queue,&b,&wake)!=pdTRUE)
                ++key_losses;
        }
    }
    ++key_scans;
    uint32_t elapsed = DWT->CYCCNT - start;
    if (elapsed > key_max_cycles) key_max_cycles = elapsed;
    portYIELD_FROM_ISR(wake);
#endif
}

void button_scan_init(QueueHandle_t button_queue) {
    s_button_queue = button_queue;

    /* Ensure all GPIO clocks are enabled (A, B, C, E used by matrix) */
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOE_PERIPH_CLOCK, TRUE);

    /* Configure passive button pins as inputs.
     *
     * PB7 (PRM) is active-HIGH, unlike PC8/PC13 which are active-LOW. It
     * needs a PULL-DOWN so the idle state reads 0 and a press reads 1.
     * Previously this was configured pull-up (copied from fulltest2.c),
     * which made PB7 always read HIGH → press was undetectable. Working
     * config confirmed against btntest2.c @ line 176 (2026-04-01 bench test).
     */
    pin_input_pullup  (GPIOC, GPIO_PINS_8);   /* PC8: POWER (active LOW) */
    pin_input_pulldown(GPIOB, GPIO_PINS_7);   /* PB7: PRM   (active HIGH) */
    pin_input_pullup  (GPIOC, GPIO_PINS_13);  /* PC13: UP   (active LOW) */

    pin_input_pullup(GPIOA, GPIO_PINS_7);
    pin_input_pullup(GPIOC, GPIO_PINS_5);
    pin_input_pullup(GPIOB, GPIO_PINS_0);
    pin_input_pullup(GPIOE, GPIO_PINS_2);
    column_init(GPIOE, GPIO_PINS_3);
    column_init(GPIOA, GPIO_PINS_8);
    column_init(GPIOC, GPIO_PINS_10);

    /* CRM clock tree: APB1 divided by two, timers run at twice PCLK1.
     * 240 MHz / 12000 / 20 = 1 kHz nominal. Check key_scans on target. */
    crm_periph_clock_enable(CRM_TMR3_PERIPH_CLOCK, TRUE);

    TMR3->ctrl1 = 0;
    TMR3->div   = 11999;
    TMR3->pr    = 19;
    TMR3->cval  = 0;
    TMR3->ists  = 0;
    TMR3->iden  = 0;

    nvic_irq_enable(TMR3_GLOBAL_IRQn, 5, 0);
}

bool button_scan_inject(uint8_t id)
{
    if (!s_button_queue || id == BTN_NONE || id > BTN_POWER) return false;
    button_id_t tap=(button_id_t)id;
#ifdef GUARDED_GUEST
    tap=(button_id_t)(tap | 0x20u);
#endif
    return xQueueSend(s_button_queue, &tap, 0) == pdTRUE;
}

void button_scan_start(void)
{
    TMR3->ists = 0;
    TMR3->iden = 1;
    TMR3->ctrl1 |= 1;
}

uint16_t button_scan_get_raw(void) { return raw_state; }
bool button_scan_power_pair(void)
{
    return raw_state==0x201 && keys.filter.held==POWER_PAIR && !keys.filter.blocked;
}
