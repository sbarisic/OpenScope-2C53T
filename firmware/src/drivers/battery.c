/* PB1 / ADC1 channel 9. See docs/design/battery.md for the V1.2.0 replay. */
#include "battery_filter.h"
#include "at32f403a_407.h"
#include "usb_debug.h"

static battery_filter_t filter = { .info.state = BAT_PENDING };
static volatile battery_info_t published = { .state = BAT_PENDING };
static volatile uint16_t history[BAT_HISTORY];
static uint8_t adc_ready;

void battery_adc_init(void)
{
    crm_periph_clock_enable(CRM_ADC1_PERIPH_CLOCK, TRUE);
    crm_adc_clock_div_set(CRM_ADC_DIV_6);

    gpio_init_type gpio_cfg;
    gpio_default_para_init(&gpio_cfg);
    gpio_cfg.gpio_pins = GPIO_PINS_1;
    gpio_cfg.gpio_mode = GPIO_MODE_ANALOG;
    gpio_init(GPIOB, &gpio_cfg);

    /* As in the factory charge screen. Never drive these status lines. */
    gpio_cfg.gpio_pins = GPIO_PINS_7 | GPIO_PINS_14;
    gpio_cfg.gpio_mode = GPIO_MODE_INPUT;
    gpio_cfg.gpio_pull = GPIO_PULL_UP;
    gpio_init(GPIOC, &gpio_cfg);

    adc_base_config_type adc_cfg;
    adc_base_default_para_init(&adc_cfg);
    adc_cfg.sequence_mode = FALSE;
    adc_cfg.repeat_mode = FALSE;
    adc_cfg.data_align = ADC_RIGHT_ALIGNMENT;
    adc_cfg.ordinary_channel_length = 1;
    adc_base_config(ADC1, &adc_cfg);

    adc_ordinary_channel_set(ADC1, ADC_CHANNEL_9, 1, ADC_SAMPLETIME_239_5);
    adc_ordinary_conversion_trigger_set(ADC1, ADC12_ORDINARY_TRIG_SOFTWARE, TRUE);
    adc_enable(ADC1, TRUE);

    /* Calibration with timeout */
    adc_calibration_init(ADC1);
    for (volatile uint32_t t = 0; t < 100000; t++)
        if (!adc_calibration_init_status_get(ADC1)) break;
    if (adc_calibration_init_status_get(ADC1)) return;
    adc_calibration_start(ADC1);
    for (volatile uint32_t t = 0; t < 100000; t++)
        if (!adc_calibration_status_get(ADC1)) break;

    adc_ready = !adc_calibration_status_get(ADC1);
}

static uint16_t read_raw(void)
{
    adc_flag_clear(ADC1, ADC_CCE_FLAG);
    adc_ordinary_software_trigger_enable(ADC1, TRUE);
    for (unsigned t = 0; t < 4096; ++t)
        if (adc_flag_get(ADC1, ADC_CCE_FLAG) != RESET)
            return adc_ordinary_conversion_data_get(ADC1);
    return 0;
}

void battery_update(void)
{
    uint16_t samples[BAT_BURST] = {0};
    if (adc_ready) {
        for (unsigned i = 0; i < BAT_BURST; ++i)
            if (!(samples[i] = read_raw())) break;
    }
    unsigned port = GPIOC->idt;
    unsigned pins = ((port >> 7) & 1u) | ((port >> 13) & 2u);
    battery_filter(&filter, samples, pins, usb_debug_connected());
    const battery_info_t *b = &filter.info;
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    history[b->tick % BAT_HISTORY] = b->mv ? battery_mv(b->raw) : 0;
    published = *b;
    __set_PRIMASK(mask);
}

battery_info_t battery_info(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    battery_info_t b = published;
    __set_PRIMASK(mask);
    return b;
}

uint16_t battery_history(uint32_t tick) { return history[tick % BAT_HISTORY]; }
uint16_t battery_read_mv(void) { return published.mv; }
uint8_t battery_percent(void) { return published.pct; }
uint8_t battery_is_critical(void) { return published.low >= 10; }
uint8_t battery_is_charging(void) { return published.state == BAT_CHARGING; }
/* Count real samples, not repaints of a cached critical flag. */
uint8_t battery_shutdown_due(void) { return published.low >= 39; }
