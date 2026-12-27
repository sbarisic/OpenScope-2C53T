/*
 * OpenScope 2C53T - Battery Voltage Monitor
 * PB1 / ADC1 Channel 9, 239.5-cycle sample time
 */

#ifndef BATTERY_H
#define BATTERY_H

#include <stdint.h>
#include <stdbool.h>

/* Low two bits encode actual levels: bit 0 PC7, bit 1 PC14. */
enum { BAT_CONFLICT, BAT_DONE, BAT_CHARGING, BAT_IDLE, BAT_PENDING };
enum { BAT_HISTORY = 60, BAT_SAMPLES = 64 };
enum { RUN_UNAVAILABLE, RUN_LEARNING, RUN_UNSTEADY, RUN_ESTIMATE };
typedef struct {
    uint16_t minutes, last_minutes, estimated_ma, usable_mah;
    uint8_t samples, state, window_seconds;
} battery_runtime_t;
typedef struct {
    uint32_t tick;
    uint16_t raw, mv, spread, ref, supply, sample;
    uint8_t valid, pins, state, usb, pct, low;
} battery_info_t;

typedef struct {
    uint32_t tick;
    uint16_t raw, ref, supply, sample, spread;
} battery_record_t;

battery_info_t battery_info(void);
battery_runtime_t battery_runtime(void);

#if defined(CH1_STREAM) && !defined(SDR_GUEST) && !defined(BATTERY_NO_RESEARCH)
#define BATTERY_RESEARCH
/* Local RAM only. USB exports the fields individually as decimal CSV. */
typedef struct {
    uint16_t tick;
    uint16_t mv:13, profile:2, start:1;
} battery_minute_t;
bool battery_minute(unsigned index, battery_minute_t *point);
#endif
battery_record_t battery_record(unsigned usb);
void battery_tick_1ms(void);
uint16_t battery_history(uint32_t tick);
uint8_t battery_shutdown_due(void);

/* Initialize ADC1 for battery voltage reading on PB1 */
void battery_adc_init(void);

/* Call once per second to process the window and update state */
void battery_update(unsigned periods);

/* Read averaged battery voltage in millivolts (no ADC access, returns cached) */
uint16_t battery_read_mv(void);

/* Display estimate. A manually marked full point can be exceeded. */
uint8_t battery_percent(void);
extern uint16_t battery_full_mv; /* 0 selects the default discharge curve */
bool battery_save_full(uint16_t mv);
static inline bool battery_full_valid(unsigned mv)
{
    return mv >= 3740 && mv <= 4500;
}
static inline unsigned battery_fill(unsigned pct)
{
    return pct > 100 ? 100 : pct;
}

/* Returns 1 if debounced charger pin indicates charging */
uint8_t battery_is_charging(void);

/* Returns 1 if voltage critically low (legacy raw cutoff) — should auto-shutdown */
uint8_t battery_is_critical(void);

#endif
