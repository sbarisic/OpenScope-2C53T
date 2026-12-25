/*
 * OpenScope 2C53T - continuity buzzer drive.
 *
 * The buzzer is on PB9, a TMR11_CH1 tone as stock drives it (buzzer_pwm.c, #94).
 * The beep follows the meter SoC's BUZ tone on PC3, counted by EXINT3 as stock
 * does. Fast (the default) uses this signal alone. Only numeric settings
 * let the decoded reading mute the tone above the selected threshold or
 * provide a fallback before the first tone. See continuity_buzzer.c and EXP-93.
 */
#ifndef CONTINUITY_BUZZER_H
#define CONTINUITY_BUZZER_H

#include <stdbool.h>
#include <stdint.h>

/* Debounced PC3 tone only, independent of the reading and USB test beeps. */
bool continuity_buzzer_pc3_active(void);
void continuity_buzzer_init(void);
unsigned buzzer_stack_free(void);
void continuity_buzzer_create_task(void);
void continuity_buzzer_force_ms(uint32_t duration_ms);
void continuity_buzzer_snapshot(bool *task_started, bool *active,
                                uint32_t *start_count,
                                uint32_t *create_fail_count);

/* The continuity tone (default 2.7 kHz, 40 %; stock is 2 kHz). RAM only. */
void continuity_buzzer_tone_set(uint32_t hz, uint32_t duty_pct);
void continuity_buzzer_tone_get(uint32_t *hz, uint32_t *duty_pct);

#endif /* CONTINUITY_BUZZER_H */
