#ifndef KEYS_H
#define KEYS_H
#include "ui.h"

#define KEY(b) ((uint16_t)(1u << (b)))
#define POWER_PAIR (KEY(BTN_MENU) | KEY(BTN_POWER))

/* Each scan publishes at most one snapshot. Synthetic events are complete taps. */
typedef struct {
    uint32_t ms;
    uint16_t held, blocked;
    uint8_t tap;
} key_event_t;

typedef struct {
    uint16_t held, blocked;
    uint8_t count[16];
} key_filter_t;

uint16_t keys_matrix(const uint8_t rows[3], uint16_t *ghost);
bool keys_filter(key_filter_t *f, uint16_t raw, uint16_t ghost);

enum key_rate { ONCE, PAN, TRIG, NAV, TIMEBASE, RANGE };
#define KEY_MENU_BACK (1u << 19) /* MENU distinguishes tap from hold here */
#define MENU_HOLD_MS 500u
enum key_layer { PLAIN, SCOPE_KEYS, METER_KEYS, APP_KEYS };
typedef struct {
    uint32_t context;
    uint8_t layer, horizontal, vertical;
} key_policy_t;

typedef struct {
    uint32_t due[4], guide_at, context, menu_at;
    uint16_t held, repeat, modified, swallowed;
    uint8_t modifier;
    bool consumed, guide, menu_pending;
} key_state_t;

typedef struct {
    uint16_t press, chord, repeated;
    uint8_t modifier;
    bool recovery, long_menu;
} key_actions_t;

void keys_cancel(key_state_t *s, uint16_t held);
uint32_t keys_wait(const key_state_t *s, uint32_t now);
key_actions_t keys_step(key_state_t *s, key_policy_t p, uint16_t held,
                        uint16_t blocked, uint32_t now, bool tick);
#endif
