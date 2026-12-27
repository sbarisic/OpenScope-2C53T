#pragma once
#include "keys.h"

/* Both applications scan at 1 kHz. A hold belongs to one uninterrupted,
 * debounced POWER press. Never sum time across releases or queue loss. */
enum { POWER_HOLD_MS=4000, POWER_PROMPT_IDLE_MS=30000 };
typedef struct {
    uint32_t since;
    bool open, confirm, holding, ready;
} power_prompt_t;

/* Called on every snapshot and periodically while open. True is an
 * affirmative shutdown decision. Opening and cancellation have no effects
 * on the instrument. A release must separate every two physical choices. */
static inline bool power_prompt_step(power_prompt_t *p, const key_event_t *e,
                                     uint32_t now, bool pin_down)
{
    uint32_t when=e && !e->tap ? e->ms : now;
    if (!e) {
        if (p->holding && now-p->since>=POWER_HOLD_MS && pin_down) return true;
        if (now-p->since>=POWER_PROMPT_IDLE_MS) *p=(power_prompt_t){0};
        return false;
    }
    if (e->tap && p->open && !p->ready) return false;
    uint16_t key=e->tap ? KEY(e->tap) : e->held;
    if (p->holding) {
        if (!key && !e->blocked && when-p->since>=POWER_HOLD_MS) return true;
        p->holding=false;
    }
    bool accept=!p->open || p->ready;
    p->ready=e->tap || (!key && !e->blocked);
    if (!accept || e->blocked || !key || (key & (key-1))) return false;
    p->since=when;
    if (key==KEY(BTN_POWER)) {
        p->open=true;
        p->confirm=false;
        p->holding=!e->tap;
    } else if (p->open) {
        if (key==KEY(BTN_RIGHT) || key==KEY(BTN_DOWN)) p->confirm=true;
        if (key==KEY(BTN_LEFT) || key==KEY(BTN_UP)) p->confirm=false;
        if (key==KEY(BTN_OK) && p->confirm && !e->tap) return true;
        if (key==KEY(BTN_MENU) || (key==KEY(BTN_OK) && !p->confirm))
            *p=(power_prompt_t){0};
    }
    return false;
}

/* Publish a single byte to the renderer. 0 closed, 1 Cancel, 2 OK,
 * 3..103 physical hold progress. */
static inline unsigned power_prompt_view(const power_prompt_t *p,uint32_t now)
{
    if (!p->open) return 0;
    if (!p->holding) return p->confirm ? 2 : 1;
    uint32_t dt=now-p->since;
    return 3+(dt>=POWER_HOLD_MS ? 100 : dt/(POWER_HOLD_MS/100));
}
