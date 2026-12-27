/* Display-only projection. Values use 1/256 ADC counts (avg_sample.h).
 * scope_geom.h and scope_cal.h set eight divisions of 32 counts each.
 * The split view can move the zero line while preserving volts/div. */
#ifndef SCOPE_VERTICAL_H
#define SCOPE_VERTICAL_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    GRATICULE_AUTO,       /* fit the sample span to the band */
    GRATICULE_TRUE,       /* fixed slope, factory zero or record code 128 */
    GRATICULE_CENTERED    /* fixed slope, center the visible signal */
} scope_graticule_t;

typedef struct {
    bool on, missing;
    int16_t y_top, y_bot;
    int origin_y, origin_q8;
    int h, span;
    const volatile int8_t *fr;
} trace_map_t;

static inline trace_map_t trace_map_make(scope_graticule_t mode, int top, int bot,
                                        int plot_h, int lo, int hi,
                                        const volatile int8_t *fr)
{
    trace_map_t a = { .on = true, .y_top = top, .y_bot = bot, .fr = fr };
    if (mode == GRATICULE_AUTO) {
        const int min_span = (fr ? 2 : 8) * 256;
        a.origin_y = bot - 2;
        a.origin_q8 = lo;
        a.span = hi - lo < min_span ? min_span : hi - lo;
        a.h = bot - top - 3;
        if (a.h < 4) a.h = 4;
    } else {
        /* A floating midpoint is for viewing differences only. TRUE
         * starts at the legacy origin until a factory zero is supplied. */
        a.origin_y = (top + bot) / 2;
        a.origin_q8 = mode == GRATICULE_TRUE ? 128 * 256 : (lo + hi) / 2;
        a.span = 256 * 256;
        a.h = plot_h;
    }
    return a;
}

/* Only the intercept changes. USB samples are raw, but the normal
 * scope record already includes FPGA_ADC_OFFSET, in whole counts. */
static inline void trace_map_zero(trace_map_t *a, uint16_t raw_q8, int offset)
{
    if (raw_q8) a->origin_q8 = raw_q8 + offset * 256;
}

/* Pure display transforms. Keep origins separate from acquisition position. */
static inline int pan_limit(int n, int lo, int hi)
{
    return n < lo ? lo : n > hi ? hi : n;
}

/* In a split band the midpoint only leaves two divisions either side
 * of ground. Move ground in half divisions when a unipolar trace would
 * hit an edge. Keep ground visible and the gain unchanged. A signal
 * spanning too many divisions still needs a coarser range. Apply user
 * pan separately, so it remains possible to move a trace off screen. */
static inline void trace_map_place_zero(trace_map_t *a, int lo, int hi)
{
    const int top = a->y_top + 3, bot = a->y_bot - 4;
    const int up = ((hi - a->origin_q8) * a->h + 32768) >> 16;
    const int down = ((lo - a->origin_q8) * a->h + 32768) >> 16;
    const int ymin = top + (up > 0 ? up : 0);
    const int ymax = bot + (down < 0 ? down : 0);
    const int step = (a->h + 8) / 16;
    int y = a->origin_y;
    if (ymin > ymax) {
        y = (ymin + ymax) / 2;
    } else if (y < ymin) {
        y += ((ymin - y + step - 1) / step) * step;
        if (y > ymax) y = ymax;
    } else if (y > ymax) {
        y -= ((y - ymax + step - 1) / step) * step;
        if (y < ymin) y = ymin;
    }
    a->origin_y = pan_limit(y, top, bot);
}

static inline int pan_start(int aligned, int offset, int record, int width)
{
    return pan_limit(aligned + offset, 0, record > width ? record - width : 0);
}

static inline int16_t trace_y_fine(const trace_map_t *a, int value_q8)
{
    int dy = (value_q8 - a->origin_q8) * a->h;
    /* Round to the nearest pixel with the same tie rule on both sides
     * so steps of 32 counts always move exactly one grid division.
     * GCC on Cortex-M and the host uses arithmetic signed right shift. */
    int pixels = a->span == 65536 ? (dy + 32768) >> 16
                                 : dy / a->span;
    int y = a->origin_y - pixels;
    if (y < a->y_top) y = a->y_top;
    if (y >= a->y_bot) y = a->y_bot - 1;
    return (int16_t)y;
}

static inline int16_t trace_y(const trace_map_t *a, uint8_t sample)
{
    return trace_y_fine(a, (int)sample * 256);
}

static inline float trace_counts_per_pixel(const trace_map_t *a)
{
    return a->on && a->h > 0 ? (float)a->span / (256.0f * (float)a->h) : 0.0f;
}

#endif
