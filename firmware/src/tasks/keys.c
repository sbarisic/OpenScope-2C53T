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

/* Only arrows repeat. Cancel a held repeat on policy change, ambiguity
 * or conflicting directions. Queue overflow cannot leave a synthetic hold. */
uint16_t keys_update(key_repeat_t *k, uint16_t raw, uint16_t ghost,
                     enum key_rate horizontal, enum key_rate vertical)
{
    uint16_t prev=k->filter.held;
    keys_filter(&k->filter,raw,ghost);
    uint16_t held=k->filter.held, emit=held & ~prev;
    for (unsigned i=0;i<4;i++) {
        unsigned bit=KEY(BTN_UP+i);
        unsigned rate=(bit & VERT) ? vertical : horizontal;
        unsigned axis=(bit & VERT) ? VERT : HORIZ;
        if ((held & axis)==axis) {
            emit &= ~axis;
            k->ticks[i]=0;
        } else if (emit & bit) {
            k->rates[i]=rate;
            k->ticks[i]=rate==RANGE ? 400 : 300;
        } else if (!(held & raw & bit) || k->rates[i]!=rate) {
            k->ticks[i]=0;
        } else if (rate && k->ticks[i] && !--k->ticks[i]) {
            emit |= bit;
            k->ticks[i]=periods[rate];
        }
    }
    return emit;
}
