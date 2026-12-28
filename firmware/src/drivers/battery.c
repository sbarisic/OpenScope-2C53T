/* PB1 / ADC1 channel 9. See docs/design/battery.md for the V1.2.0 replay. */
#include "battery_filter.h"
#include "battery_runtime.h"
#include "battery_profile.h"
#ifdef BATTERY_RESEARCH
#include "battery_research.h"
static volatile battery_log_t research;
#endif
#include "at32f403a_407.h"
#include "usb_debug.h"

static battery_filter_t filter = { .info.state = BAT_PENDING };
static volatile battery_info_t published = { .state = BAT_PENDING };
#ifdef RS3
#include "rs3_boot.h"
#include "rs3_services.h"
#include <stddef.h>
typedef struct {
    uint16_t graph[BAT_HISTORY];
    battery_trend_t trend_state;
    battery_info_t previous;
    uint16_t minutes;
    uint16_t version;
} snapshot_t;
_Static_assert(sizeof(snapshot_t)<=sizeof RS3_STATE->battery,"battery handoff");
static snapshot_t *const snapshot=(void *)RS3_STATE->battery;
#define history (snapshot->graph)
static uint32_t history_crc(void)
{
    uint32_t c=~0u;
    const unsigned char *p=(const void*)snapshot;
    for(unsigned n=0;n<sizeof *snapshot;n++) {
        c^=p[n];
        for(unsigned j=0;j<8;j++) c=(c>>1)^((0u-(c&1))&0xedb88320u);
    }
    return ~c;
}
#else
static volatile uint16_t history[BAT_HISTORY];
#endif
uint16_t battery_full_mv;
static volatile battery_record_t records[2];
static volatile battery_runtime_t runtime;
static battery_window_t window;
static volatile uint8_t adc_ready;
static uint8_t countdown, pending;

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
    adc_cfg.sequence_mode = TRUE;
    adc_cfg.repeat_mode = FALSE;
    adc_cfg.data_align = ADC_RIGHT_ALIGNMENT;
    adc_cfg.ordinary_channel_length = 1;
    adc_base_config(ADC1, &adc_cfg);

    /* Independent result registers avoid DMA contention with CAN/flash.
     * Discard the first conversion after each mux change. At 20 MHz the
     * 239.5-cycle aperture exceeds VINTRV's minimum 5.1 us. */
    adc_tempersensor_vintrv_enable(TRUE);
    adc_preempt_channel_length_set(ADC1, 4);
    for (unsigned rank=1; rank<=4; ++rank)
        adc_preempt_channel_set(ADC1, rank<=2 ? ADC_CHANNEL_9 : ADC_CHANNEL_17,
                                rank, ADC_SAMPLETIME_239_5);
    adc_preempt_conversion_trigger_set(ADC1, ADC12_PREEMPT_TRIG_SOFTWARE, TRUE);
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

/* TMR3 launches at staggered intervals and collects on the next tick.
 * A late or incomplete sequence cannot recycle the preceding sample. */
void battery_tick_1ms(void)
{
    if (!adc_ready) return;
    if (pending) {
        pending=0;
        if (adc_flag_get(ADC1,ADC_PCCE_FLAG)!=RESET) {
            unsigned i=window.count++;
            window.raw[i]=ADC1->pdt2;
            window.ref[i]=ADC1->pdt4;
        }
    }
    if (window.count>=BAT_SAMPLES) return;
    if (countdown) { --countdown; return; }
    static const uint8_t spacing[]={13,16,15,12,17,14,16,17};
    countdown=spacing[window.count%8]-1;
    adc_flag_clear(ADC1,ADC_PCCE_FLAG);
    adc_preempt_software_trigger_enable(ADC1,TRUE);
    pending=1;
}

void battery_update(unsigned periods)
{
    /* Hand off one window without blocking any interrupt during filtering. */
    uint8_t ready=adc_ready;
    adc_ready=0;
    __DMB();
    unsigned port=GPIOC->idt;
    unsigned pins=((port>>7)&1u)|((port>>13)&2u);
    unsigned usb=usb_debug_connected();
    static uint8_t previous, settled;
    if (usb!=previous) {
        previous=usb;
        settled=0;
    }
#ifdef RS3
    rs_filter(&filter,&window,pins,usb);
#else
    battery_filter(&filter,&window,pins,usb);
#endif
    const battery_info_t *b=&filter.info;
    if (!b->mv) settled=0;
    else if (settled<5) ++settled;
    window.count=0;
    countdown=pending=0;
    __DMB();
    adc_ready=ready;

#if defined(CH1_STREAM) && (!defined(SDR_GUEST) || defined(RS3))
#ifndef RS3
    static battery_trend_t trend;
#endif
    unsigned profile=0;
#ifdef BATTERY_PROFILES
    profile=bp_active;
#endif
#ifdef BATTERY_RESEARCH
    battery_log_step(&research,b,profile,periods);
#endif
#ifdef RS3
    battery_runtime_t estimate=rs_runtime(&snapshot->trend_state,b,profile,periods);
#else
    battery_runtime_t estimate=runtime_step(&trend,b,profile,periods);
#endif
    /* A USB connection invalidates the live trend. Keep the final estimate
     * available to the first USB status query without resuming that fit. */
    if (estimate.state==RUN_UNAVAILABLE
#ifdef RS3
        || estimate.state==RUN_LEARNING
#endif
    ) {
        estimate.last_minutes=runtime.last_minutes;
        estimate.estimated_ma=runtime.estimated_ma;
        estimate.usable_mah=runtime.usable_mah;
    } else estimate.last_minutes=estimate.minutes;
#else
    (void)periods;
#endif
    uint32_t mask=__get_PRIMASK();
    __disable_irq();
#if defined(CH1_STREAM) && (!defined(SDR_GUEST) || defined(RS3))
    runtime=estimate;
#endif
    history[b->tick%BAT_HISTORY]=b->mv ? b->sample : 0;
    published=*b;
    /* Retain the last fully settled second in either USB state across a
     * cable change. USB configured distinguishes hosts, not power sources. */
    if (settled>=5)
        records[usb]=(battery_record_t){b->tick,b->raw,b->ref,b->supply,b->sample,b->spread};
    __set_PRIMASK(mask);
}

#ifdef BATTERY_RESEARCH
bool battery_minute(unsigned index, battery_minute_t *point)
{
    /* Only the timer task writes. USB prevents new rows during a dump. */
    uint32_t mask=__get_PRIMASK();
    __disable_irq();
    bool ok=battery_log_read(&research,index,point);
    __set_PRIMASK(mask);
    return ok;
}
#endif

battery_runtime_t battery_runtime(void)
{
    uint32_t mask=__get_PRIMASK();
    __disable_irq();
    battery_runtime_t r=runtime;
    __set_PRIMASK(mask);
    return r;
}

battery_record_t battery_record(unsigned usb)
{
    uint32_t mask=__get_PRIMASK();
    __disable_irq();
    battery_record_t r=records[!!usb];
    __set_PRIMASK(mask);
    return r;
}

battery_info_t battery_info(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    battery_info_t b = published;
    unsigned full = battery_full_mv;
    __set_PRIMASK(mask);
    if (full && b.mv) b.pct = battery_display_pct(b,full);
#ifdef RS3
    if(snapshot->version) b.pct=battery_handoff_pct(b,snapshot->previous);
#endif
    return b;
}

uint16_t battery_history(uint32_t tick) { return history[tick % BAT_HISTORY]; }
uint16_t battery_read_mv(void) { return published.mv; }
uint8_t battery_percent(void) { return battery_info().pct; }
uint8_t battery_is_critical(void) { return published.low >= 10; }
uint8_t battery_is_charging(void) { return published.state == BAT_CHARGING; }
/* Count real samples, not repaints of a cached critical flag. */
uint8_t battery_shutdown_due(void) { return published.low >= 39; }

#ifdef RS3
/* Only a requested software switch preserves the graph. The old load's
 * voltage step must never contribute to a new discharge regression. */
void rs3_battery_save(void)
{
    battery_info_t b=battery_info();
    if(b.mv || !snapshot->version || b.tick-snapshot->previous.tick>=3)
        snapshot->previous=b;
    snapshot->minutes=runtime.minutes?runtime.minutes:runtime.last_minutes;
    snapshot->version=1;
    RS3_STATE->history_crc=history_crc();
}
void rs3_battery_restore(void)
{
    if(RS3_STATE->history_crc && snapshot->version==1 &&
       history_crc()==RS3_STATE->history_crc) {
        filter.info.tick=snapshot->previous.tick;
        filter.info.pct=snapshot->previous.pct;
        published=filter.info;
        runtime.last_minutes=snapshot->minutes;
    } else memset(snapshot,0,sizeof *snapshot);
    memset(&snapshot->trend_state,0,sizeof snapshot->trend_state);
    RS3_STATE->history_crc=0;
}
#endif
