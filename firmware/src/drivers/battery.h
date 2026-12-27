/*
 * OpenScope 2C53T - Battery Voltage Monitor
 * PB1 / ADC1 Channel 9, 239.5-cycle sample time
 */

#ifndef BATTERY_H
#define BATTERY_H

#include <stdint.h>

/* Low two bits encode actual levels: bit 0 PC7, bit 1 PC14. */
enum { BAT_CONFLICT, BAT_DONE, BAT_CHARGING, BAT_IDLE, BAT_PENDING };
enum { BAT_HISTORY = 60, BAT_SAMPLES = 64 };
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
battery_record_t battery_record(unsigned usb);
void battery_tick_1ms(void);
uint16_t battery_history(uint32_t tick);
uint8_t battery_shutdown_due(void);

/* Initialize ADC1 for battery voltage reading on PB1 */
void battery_adc_init(void);

/* Call once per second to process the window and update state */
void battery_update(void);

/* Read averaged battery voltage in millivolts (no ADC access, returns cached) */
uint16_t battery_read_mv(void);

/* Get battery percentage estimate (0-100) */
uint8_t battery_percent(void);

/* Returns 1 if debounced charger pin indicates charging */
uint8_t battery_is_charging(void);

/* Returns 1 if voltage critically low (legacy raw cutoff) — should auto-shutdown */
uint8_t battery_is_critical(void);

#endif
