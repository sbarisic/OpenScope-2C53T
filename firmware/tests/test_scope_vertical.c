#include <assert.h>
#include <stdio.h>
#include "scope_state.h"

static void check_height(int h)
{
    const int top = SCOPE_PLOT_TOP, mid = top + h / 2;
    const int div = h / 8;
    for (int base = 0; base < 256; base++) {
        trace_map_t m = trace_map_make(GRATICULE_CENTERED, top, top + h, h,
                                       base * 256, base * 256, NULL);
        assert(trace_y(&m, base) == mid);
        if (base < 224) assert(trace_y(&m, base + 32) == mid - div);
        if (base > 31) assert(trace_y(&m, base - 32) == mid + div);
        assert(trace_counts_per_pixel(&m) == 256.0f / (float)h);
    }
    /* CH1 at 637 mV/div with an off-center baseline. */
    trace_map_t a = trace_map_make(GRATICULE_CENTERED, top, top + h, h,
                                   40 * 256, 44 * 256, NULL);
    assert(trace_y(&a, 42) == mid);
    assert(trace_y(&a, 41) - trace_y(&a, 42) <= 1);
    assert(trace_y(&a, 40) - trace_y(&a, 44) <= 4);
    int8_t frac = 64;
    trace_map_t b = trace_map_make(GRATICULE_CENTERED, top, mid - 1, h,
                                   0, 255 * 256, &frac);
    assert(trace_y(&b, 0) == mid - 2 && trace_y(&b, 255) == top);
    assert(trace_y_fine(&b, 100 * 256 + frac) -
           trace_y_fine(&b, 132 * 256 + frac) == div);
    trace_map_t c = trace_map_make(GRATICULE_TRUE, mid + 1, top + h, h, 0, 0, NULL);
    assert(trace_y(&c, 128) == (mid + 1 + top + h) / 2);
    assert(trace_y(&c, 128) - trace_y(&c, 160) == div);
    for (int band = 0; band < 2; ++band) {
        int t = band ? mid + 1 : top, end = band ? top + h : mid - 1;
        for (int dir = -1; dir <= 1; dir += 2) {
            trace_map_t m = trace_map_make(GRATICULE_TRUE, t, end, h, 0, 0, NULL);
            trace_map_zero(&m, 128 * 256, -28);
            trace_map_place_zero(&m, 70 * 256, 130 * 256);
            assert(m.origin_y == (t + end) / 2);
            int peak = 100 + dir * 87;
            trace_map_place_zero(&m, (dir < 0 ? peak : 100) * 256,
                                     (dir > 0 ? peak : 100) * 256);
            assert(trace_y(&m, peak) >= t + 3 && trace_y(&m, peak) <= end - 4);
            assert(trace_y(&m, 100) == m.origin_y);
            assert(trace_y(&m, 100) - trace_y(&m, 100 + 32 * dir) == dir * div);
            assert(trace_counts_per_pixel(&m) == 256.0f / h);
        }
    }
    trace_map_t d = trace_map_make(GRATICULE_AUTO, top, top + h, h,
                                   40 * 256, 44 * 256, NULL);
    assert(trace_y(&d, 40) - trace_y(&d, 44) == (h - 3) / 2);
}

int main(void)
{
    scope_state_t state;
    scope_state_init(&state);
#ifdef CH1_STREAM
    assert(state.graticule == GRATICULE_CENTERED);
#else
    assert(state.graticule == GRATICULE_AUTO);
#endif
    check_height(SCOPE_PLOT_BOT_SHORT - SCOPE_PLOT_TOP);
    check_height(SCOPE_PLOT_H_MAX);
    puts("PASS vertical scale, centering, split, averaging, legacy modes");
}
