/* Phase-continuous binary FSK for short GEN test bursts.
 * A 128 kHz clock divides 240 MHz exactly. With 1 kHz tone spacing and
 * integer milliseconds per symbol, both choices advance phase by the
 * same amount modulo a cycle. A receiver can coherently integrate even
 * after a gap of many symbols without knowing the intervening data. */
#ifndef GEN_FSK_H
#define GEN_FSK_H
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t step[2], phase, period, remaining, total, index, length;
    uint8_t bits[64];
} gen_fsk_t;

static inline bool gen_fsk_number(const char **cursor, unsigned *n)
{
    const char *s = *cursor;
    unsigned v = 0;
    while (*s >= '0' && *s <= '9') {
        v = 10 * v + (unsigned)(*s++ - '0');
        if (v > 24500) return false;
    }
    if (!v || *s != ' ') return false;
    *n = v;
    *cursor = s + 1;
    return true;
}

static inline bool gen_fsk_plan(gen_fsk_t *p, const char *s)
{
    unsigned hz, rate, repeat;
    if (!gen_fsk_number(&s, &hz) || hz < 6000 ||
        !gen_fsk_number(&s, &rate) || 1000 % rate ||
        !gen_fsk_number(&s, &repeat) || repeat > 255) return false;
    p->length = 0;
    while (*s) {
        if (p->length >= sizeof(p->bits) || (*s != '0' && *s != '1')) return false;
        p->bits[p->length++] = (uint8_t)(*s++ - '0');
    }
    if (!p->length || p->length * repeat > 24 * rate) return false;
    p->step[0] = hz - 500;
    p->step[1] = hz + 500;
    p->phase = 96000; /* start at the trough of a sine */
    p->remaining = p->period = 128000 / rate;
    p->total = p->length * repeat * p->period;
    p->index = 0;
    return true;
}

/* Index a 256-entry sine table with an exact fractional phase remainder.
 * Half-buffer boundaries need not coincide with a carrier cycle. */
static inline void gen_fsk_fill(gen_fsk_t *p, uint16_t *out, const uint16_t *lut)
{
    for (unsigned i = 0; i < 128; i++) {
        if (!p->total) { out[i] = 0; continue; }
        out[i] = lut[p->phase / 500];
        p->phase += p->step[p->bits[p->index]];
        if (p->phase >= 128000) p->phase -= 128000;
        p->total--;
        if (!--p->remaining) {
            p->remaining = p->period;
            if (++p->index == p->length) p->index = 0;
        }
    }
}
#endif
