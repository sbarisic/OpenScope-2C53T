#ifndef KEYS_H
#define KEYS_H
#include "ui.h"

#define KEY(b) ((uint16_t)(1u << (b)))
#define POWER_PAIR (KEY(BTN_MENU) | KEY(BTN_POWER))

typedef struct {
    uint16_t held, blocked;
    uint8_t count[16];
} key_filter_t;

uint16_t keys_matrix(const uint8_t rows[3], uint16_t *ghost);
bool keys_filter(key_filter_t *f, uint16_t raw, uint16_t ghost);

enum key_rate { ONCE, PAN, TRIG, NAV, TIMEBASE, RANGE };

typedef struct {
    key_filter_t filter;
    uint16_t ticks[4];
    uint8_t rates[4];
} key_repeat_t;
uint16_t keys_update(key_repeat_t *k, uint16_t raw, uint16_t ghost,
                     enum key_rate horizontal, enum key_rate vertical);
#endif
