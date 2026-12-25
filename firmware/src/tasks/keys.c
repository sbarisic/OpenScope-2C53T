#include "keys.h"

/* Columns PE3, PA8, PC10. Rows PA7, PC5, PB0, PE2. See button_map_confirmed.md. */
uint16_t keys_matrix(const uint8_t rows[3], uint16_t *ghost)
{
    static const uint8_t map[3][4] = {
        { BTN_CH2, BTN_DOWN, BTN_SAVE, BTN_MENU },
        { BTN_TRIGGER, BTN_SELECT, BTN_MOVE, BTN_RIGHT },
        { BTN_LEFT, BTN_CH1, BTN_OK, BTN_AUTO }
    };
    uint16_t result = 0;
    *ghost = 0;
    for (unsigned c = 0; c < 3; c++) {
        unsigned ambiguous = 0;
        for (unsigned j = 0; j < 3; j++) {
            unsigned both = rows[c] & rows[j];
            if (j != c && (both & (both - 1))) ambiguous |= both;
        }
        for (unsigned r = 0; r < 4; r++) {
            if (rows[c] & (1u << r)) result |= KEY(map[c][r]);
            if (ambiguous & (1u << r)) *ghost |= KEY(map[c][r]);
        }
    }
    return result;
}

bool keys_filter(key_filter_t *f, uint16_t raw, uint16_t ghost)
{
    uint16_t held = f->held, blocked = f->blocked;
    f->blocked |= ghost;
    f->held &= ~ghost;
    for (unsigned i = 1; i <= BTN_POWER; i++) {
        uint16_t bit = KEY(i);
        /* A rectangle can collapse to a perfectly plausible false tap.
         * Rearm each corner only after ten clean released samples. */
        if (f->blocked & bit) {
            if (raw & bit) f->count[i] = 0;
            else if (++f->count[i] >= 10) {
                f->blocked &= ~bit;
                f->count[i] = 0;
            }
        } else if (!((f->held ^ raw) & bit)) f->count[i] = 0;
        else if (++f->count[i] >= 10) {
            f->held ^= bit;
            f->count[i] = 0;
        }
    }
    return held != f->held || blocked != f->blocked;
}

#define VERT (KEY(BTN_UP) | KEY(BTN_DOWN))
#define HORIZ (KEY(BTN_LEFT) | KEY(BTN_RIGHT))
static const uint8_t periods[] = { 0, 20, 50, 80, 100, 200 };

void keys_cancel(key_state_t *s, uint16_t held)
{
    *s = (key_state_t){ .held = held, .swallowed = held };
}

static uint32_t remaining(uint32_t when, uint32_t now)
{
    return (int32_t)(when - now) > 0 ? when - now : 0;
}

uint32_t keys_wait(const key_state_t *s, uint32_t now)
{
    uint32_t wait = 100;
    if (s->menu_pending && remaining(s->menu_at,now)<wait)
        wait = remaining(s->menu_at,now);
    if (s->modifier == BTN_PRM && !s->guide) {
        uint32_t t = remaining(s->guide_at, now);
        if (t < wait) wait = t;
    }
    for (unsigned i = 0; i < 4; i++) {
        if (!(s->repeat & KEY(BTN_UP+i))) continue;
        uint32_t t = remaining(s->due[i], now);
        if (t < wait) wait = t;
    }
    return wait;
}

key_actions_t keys_step(key_state_t *s, key_policy_t p, uint16_t held,
                        uint16_t blocked, uint32_t now, bool tick)
{
    key_actions_t a = {0};
    if (s->context != p.context) {
        keys_cancel(s, s->held);
        s->context = p.context;
    }
    uint16_t down = held & ~s->held;
    s->held = held;
    s->swallowed &= held;
    held &= ~s->swallowed;
    s->repeat &= held;
    s->modified &= held;
    if (down & KEY(BTN_POWER)) {
        keys_cancel(s, s->held);
        a.press = KEY(BTN_POWER);
        a.recovery = !blocked && s->held == POWER_PAIR;
        return a;
    }
    if ((p.context & KEY_MENU_BACK) && (down & KEY(BTN_MENU))) {
        keys_cancel(s, s->held);
        s->context = p.context;
        s->menu_pending = true;
        s->menu_at = now + MENU_HOLD_MS;
    }
    if (s->menu_pending) {
        bool expired = !remaining(s->menu_at,now);
        if (expired || !(s->held & KEY(BTN_MENU))) {
            a.long_menu = expired;
            a.press = KEY(BTN_MENU);
            s->menu_pending = false;
        }
        return a;
    }
    /* Open View on press. Don't dispatch an arrow from the same scan
     * to the underlying meter or start its repeat timer. */
    if (p.layer == METER_KEYS && (down & KEY(BTN_PRM))) {
        s->repeat = 0;
        a.press = KEY(BTN_PRM);
        return a;
    }
    if (s->modifier) {
        uint16_t mod = KEY(s->modifier);
        if (s->modifier == BTN_PRM && !remaining(s->guide_at, now))
            s->guide = s->consumed = true;
        if (!(held & mod)) {
            if (!s->consumed && !(blocked & mod)) a.press |= mod;
            s->repeat &= ~s->modified;
            s->modified = s->modifier = 0;
            s->guide = s->consumed = false;
        }
    }
    if (!s->modifier && p.layer == SCOPE_KEYS) {
        if (down & KEY(BTN_PRM)) s->modifier = BTN_PRM;
        else if (down & KEY(BTN_TRIGGER)) s->modifier = BTN_TRIGGER;
        if (s->modifier) {
            s->guide_at = now + 300;
            s->repeat = 0;
            s->consumed = (held & ~down) != 0;
        }
    }
    a.modifier = s->modifier;
    if (s->modifier) {
        down &= ~KEY(s->modifier);
        uint16_t allowed = HORIZ | VERT | KEY(BTN_SELECT);
        if (s->modifier == BTN_TRIGGER) allowed |= KEY(BTN_CH1) | KEY(BTN_CH2);
        if (down || blocked) s->consumed = true;
        a.chord = down & allowed;
        s->modified |= a.chord;
        down = 0;
    }
    a.press |= down;
    for (unsigned i = 0; i < 4; i++) {
        uint16_t bit = KEY(BTN_UP+i), axis = i < 2 ? VERT : HORIZ;
        if ((held & axis) == axis) {
            a.press &= ~bit;
            a.chord &= ~bit;
            s->repeat &= ~bit;
            continue;
        }
        uint8_t rate = i < 2 ? p.vertical : p.horizontal;
        if (s->modified & bit)
            rate = s->modifier == BTN_PRM ? PAN : TRIG;
        if (rate == ONCE) continue;
        if ((a.press | a.chord) & bit) {
            s->repeat |= bit;
            s->due[i] = now + (rate == RANGE ? 400 : 300);
        } else if (tick && (s->repeat & bit) && !remaining(s->due[i], now)) {
            s->due[i] = now + periods[rate];
            a.repeated |= bit;
            if (s->modified & bit) a.chord |= bit;
            else a.press |= bit;
        }
    }
    return a;
}
