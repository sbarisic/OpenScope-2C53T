/* Retained columns shared by Graph and Stats. A structural repaint seeds
 * all spans and fields before any partial redraw can use the cache. */
#include "font_blend.h"
enum {
    FIELD_VALUE, FIELD_UNIT, FIELD_ACDC, FIELD_WAVE, FIELD_RANGE,
    FIELD_MIN, FIELD_MAX, FIELD_AVG, FIELD_PP, FIELD_COUNT,
    FIELD_LEFT, FIELD_RIGHT, FIELD_MIN_LABEL, FIELD_MAX_LABEL, FIELD_COUNT_MAX
};

typedef struct {
    char text[20];
    uint16_t color;
} meter_field_t;

typedef struct {
    uint8_t top, end;
} plot_span_t;

typedef struct {
    int16_t marker;                      /* -1 when hidden */
    uint16_t left, right;
    char caption[24];
} plot_overlay_t;

typedef struct {
    meter_field_t fields[FIELD_COUNT_MAX];
    plot_span_t spans[CHART_W];
    plot_overlay_t overlay;
    uint16_t prior[CHART_H];
    bool histogram;
} meter_picture_t;

static meter_picture_t retained;
static meter_picture_t *const picture = &retained;
_Static_assert(sizeof(meter_picture_t) <= 1200, "meter display cache budget");

/* A run contains the final colors, including antialiased edges. Even a
 * transition from text to a trace needs just one write per changed pixel. */
static void patch_column(unsigned x, unsigned y, unsigned h,
                         const uint16_t *old, const uint16_t *now)
{
    unsigned r = 0;
    while (r < h) {
        while (r < h && old[r] == now[r]) r++;
        unsigned start = r;
        while (r < h && old[r] != now[r]) r++;
        if (r > start) lcd_blit_rect(x, y + start, 1, r - start, now + start);
    }
}

/* The previous and next value need not have the same number of digits,
 * decimal position, color or width. Compare their union at the same anchor. */
static void meter_field(unsigned id, unsigned x, unsigned y, bool right,
                        const char *text, uint16_t color, const font_t *font,
                        bool repaint)
{
    const theme_t *th = theme_get();
    meter_field_t *last = picture ? &picture->fields[id] : NULL;
    if (repaint || !last) {
        if (right) font_draw_string_right(x, y, text, color, th->background, font);
        else font_draw_string(x, y, text, color, th->background, font);
    } else {
        if (last->color == color && !strcmp(last->text, text)) return;
        unsigned a = font_string_width(last->text, font), b = font_string_width(text, font);
        unsigned ax = right ? (x > a ? x - a : 0) : x;
        unsigned bx = right ? (x > b ? x - b : 0) : x;
        unsigned end = ax + a > bx + b ? ax + a : bx + b;
        uint16_t outside = meter_screen_last_continuity_flash ? th->success : th->background;
        uint16_t before[16], after[16], now[24];
        uint8_t alpha[24];
        coverage_palette(before, th->background, last->color);
        coverage_palette(after, th->background, color);
        for (unsigned col = ax < bx ? ax : bx; col < end && col < LCD_WIDTH; col++) {
            font_column_alpha(last->text, (uint16_t)(col - ax), font, alpha);
            for (unsigned r = 0; r < font->height; r++) picture->prior[r] =
                col < ax || col >= ax + a ? outside : before[alpha[r]];
            font_column_alpha(text, (uint16_t)(col - bx), font, alpha);
            for (unsigned r = 0; r < font->height; r++) now[r] =
                col < bx || col >= bx + b ? outside : after[alpha[r]];
            patch_column(col, y, font->height, picture->prior, now);
        }
    }
    if (last) {
        size_t n = strlen(text);
        if (n >= sizeof last->text) n = sizeof last->text - 1;
        memcpy(last->text, text, n);
        last->text[n] = '\0';
        last->color = color;
    }
}

static const char *display_unit(const meter_mode_info_t *m,
                                const meter_reading_t *r, uint8_t mode);

static void compact_reading(const meter_mode_info_t *m, uint8_t mode,
                            const meter_reading_t *reading, const char *value,
                            bool repaint)
{
    const theme_t *th = theme_get();
    const char *ac = live_ac_dc(m, reading, mode);
    const char *wave = ac[0] && live_symbol(m, reading, mode)[0] == '~' ? "~" : "";
    meter_field(FIELD_VALUE, 240, METER_TOP + 2, true, value, th->text_primary, &font_large, repaint);
    meter_field(FIELD_UNIT, UNIT_X, METER_TOP + 4, false, display_unit(m, reading, mode),
                th->ch1, &font_medium, repaint);
    meter_field(FIELD_ACDC, UNIT_X, METER_TOP + 20, false, ac, th->text_secondary, &font_small, repaint);
    meter_field(FIELD_WAVE, UNIT_X + 20, METER_TOP + 20, false, wave, th->ch1, &font_small, repaint);
}

#define HIST_X 16
#define HIST_Y (METER_TOP + 132)
#define HIST_W 288
#define HIST_H (METER_BOTTOM - HIST_Y - 22)
#define HIST_BIN_W (HIST_W / HIST_BINS)
_Static_assert(HIST_W <= CHART_W && HIST_H <= CHART_H, "plot scratch size");

static void plot_column(uint16_t *pixels, unsigned x, bool graph, plot_span_t span,
                        const plot_overlay_t *overlay, const theme_t *th)
{
    unsigned height = graph ? CHART_H : HIST_H;
    for (unsigned r = 0; r < height; r++) pixels[r] = th->background;
    if (graph && !(x & 1)) {
        pixels[CHART_H / 2] = th->grid_center;
        if (!(x & 3)) {
            pixels[CHART_H / 4] = th->grid;
            pixels[3 * CHART_H / 4] = th->grid;
        }
    }
    for (unsigned r = span.top; r < span.end; r++) pixels[r] = th->ch1;
    if (overlay->marker >= 0 && x % 6 < 2) pixels[overlay->marker] = th->highlight;
    if (x >= overlay->left && x < overlay->right) {
        uint8_t alpha[12];
        font_column_alpha(overlay->caption, x - overlay->left, &font_small, alpha);
        unsigned top = graph ? 1 : 10;
        for (unsigned r = 0; r < font_small.height; r++)
            pixels[top + r] = font_blend(th->background, th->text_secondary, alpha[r]);
    }
}

static void plot_update(unsigned x, bool graph, plot_span_t span,
                        const plot_overlay_t *overlay, bool caption_changed,
                        const theme_t *th, bool repaint)
{
    unsigned px = x + (graph ? CHART_X : HIST_X);
    unsigned py = graph ? CHART_Y : HIST_Y;
    unsigned h = graph ? CHART_H : HIST_H;
    uint16_t now[CHART_H];
    if (repaint || !picture) {
        plot_column(now, x, graph, span, overlay, th);
        lcd_blit_rect(px, py, 1, h, now);
    } else {
        const plot_overlay_t *old = &picture->overlay;
        plot_span_t prev = picture->spans[x];
        bool caption = caption_changed && ((x >= old->left && x < old->right) ||
                                           (x >= overlay->left && x < overlay->right));
        bool dot = old->marker != overlay->marker && x % 6 < 2;
        if (prev.top == span.top && prev.end == span.end && !caption && !dot) return;
        plot_column(picture->prior, x, graph, prev, old, th);
        plot_column(now, x, graph, span, overlay, th);
        patch_column(px, py, h, picture->prior, now);
    }
    if (picture) picture->spans[x] = span;
}

static unsigned graph_y(float value, float range)
{
    float normalized = (value - chart_min) / range;
    if (normalized < 0) normalized = 0;
    if (normalized > 1) normalized = 1;
    return CHART_H - 1 - (unsigned)(normalized * (CHART_H - 2));
}

static void draw_meter_chart(float current_val, bool repaint)
{
    const theme_t *th = theme_get();
    char buf[16];
    if (repaint) {
        lcd_fill_rect(CHART_X - 1, CHART_Y - 1, CHART_W + 2, 1, th->grid_center);
        lcd_fill_rect(CHART_X - 1, CHART_Y + CHART_H, CHART_W + 2, 1, th->grid_center);
        lcd_fill_rect(CHART_X - 1, CHART_Y, 1, CHART_H, th->grid_center);
        lcd_fill_rect(CHART_X + CHART_W, CHART_Y, 1, CHART_H, th->grid_center);
        font_draw_string(CHART_X + 30, CHART_Y + CHART_H + 2, "samples",
                         th->text_secondary, th->background, &font_small);
    }
    meter_field(FIELD_MIN_LABEL, 16, METER_TOP + 54, false, meter_stats_valid ? "Min:" : "",
                th->text_secondary, &font_small, repaint);
    meter_field(FIELD_MAX_LABEL, 120, METER_TOP + 54, false, meter_stats_valid ? "Max:" : "",
                th->text_secondary, &font_small, repaint);
    int digits = history_decimals;
    fmt_float(buf, sizeof buf, meter_min_val, digits);
    meter_field(FIELD_MIN, 44, METER_TOP + 54, false, meter_stats_valid ? buf : "",
                th->highlight, &font_small, repaint);
    fmt_float(buf, sizeof buf, meter_max_val, digits);
    meter_field(FIELD_MAX, 152, METER_TOP + 54, false, meter_stats_valid ? buf : "",
                th->ch1, &font_small, repaint);

    float range = chart_max - chart_min;
    if (range < 0.01f) range = 0.01f;
    plot_overlay_t overlay = { .marker = -1, .right = CHART_W - 2 };
    fmt_float(overlay.caption, sizeof overlay.caption, chart_max, 1);
    overlay.left = overlay.right - font_string_width(overlay.caption, &font_small);
    bool changed = repaint || !picture || strcmp(overlay.caption, picture->overlay.caption);
    /* A ring starts at zero until it fills. Each point owns the segment
     * toward its right neighbour, excluding the neighbour's endpoint. */
    unsigned count = chart_count;
    if (count < 2) count = 0;
    unsigned index = count == CHART_W ? chart_head : 0;
    unsigned point = 0;
    if (count) {
        point = graph_y(chart_buf[index], range);
        overlay.marker = (int16_t)graph_y(current_val, range);
    }
    for (unsigned x = 0; x < CHART_W; x++) {
        plot_span_t span = {0};
        if (x + count >= CHART_W) {
            unsigned next = point;
            if (x + 1 < CHART_W) {
                index = (index + 1) % CHART_SAMPLES;
                next = graph_y(chart_buf[index], range);
            }
            span.top = next < point ? next + 1 : point;
            span.end = next > point ? next : point + 1;
            point = next;
        }
        plot_update(x, true, span, &overlay, changed, th, repaint);
    }
    if (picture) picture->overlay = overlay;

    fmt_float(buf, sizeof buf, chart_min, 1);
    meter_field(FIELD_RIGHT, CHART_X + CHART_W, CHART_Y + CHART_H + 2, true,
                buf, th->text_secondary, &font_small, repaint);
    fmt_float(buf, sizeof buf, (float)chart_count, 0);
    meter_field(FIELD_COUNT, CHART_X, CHART_Y + CHART_H + 2, false,
                buf, th->text_secondary, &font_small, repaint);
}

static void draw_meter_stats(const meter_mode_info_t *m, bool repaint)
{
    const theme_t *th = theme_get();
    char buf[16];
    const unsigned y = METER_TOP + 42;
    if (repaint) {
        font_draw_string(16, y, "MIN", th->text_secondary, th->background, &font_small);
        font_draw_string(170, y, "MAX", th->text_secondary, th->background, &font_small);
        font_draw_string(16, y + 36, "AVG", th->text_secondary, th->background, &font_small);
        font_draw_string(170, y + 36, "P-P", th->text_secondary, th->background, &font_small);
        font_draw_string(16, y + 72, "Samples:", th->text_secondary, th->background, &font_small);
    }
    meter_field(FIELD_RANGE, 170, y + 72, false, history_unit ? history_unit : m->unit,
                th->text_secondary, &font_small, repaint);
    bool valid = meter_stats_valid && meter_avg_count;
    float values[] = { meter_min_val, meter_max_val,
                       valid ? meter_avg_accum / (float)meter_avg_count : 0,
                       meter_max_val - meter_min_val };
    uint16_t colors[] = { th->ch2, th->ch1, th->highlight, th->text_primary };
    for (unsigned i = 0; i < 4; i++) {
        fmt_float(buf, sizeof buf, values[i], history_decimals);
        meter_field(FIELD_MIN + i, (i & 1) ? 170 : 16, y + 14 + (i / 2) * 36,
                    false, valid ? buf : "---", valid ? colors[i] : th->text_secondary,
                    &font_medium, repaint);
    }
    fmt_float(buf, sizeof buf, (float)meter_avg_count, 0);
    meter_field(FIELD_COUNT, 76, y + 72, false, buf, th->text_primary, &font_small, repaint);

    bool ready = hist_total > 5;
    bool transition = repaint || !picture || ready != picture->histogram;
    plot_overlay_t overlay = { .marker = -1 };
    if (!ready) {
        strcpy(overlay.caption, "Collecting data...");
        overlay.right = font_string_width(overlay.caption, &font_small);
    }
    uint32_t peak = 1;
    for (unsigned i = 0; i < HIST_BINS; i++)
        if (hist_bins[i] > peak) peak = hist_bins[i];
    for (unsigned i = 0; i < HIST_BINS; i++) {
        unsigned height = 0;
        if (ready && hist_bins[i]) {
            height = (uint64_t)hist_bins[i] * HIST_H / peak;
            if (!height) height = 1;
        }
        unsigned x = i * HIST_BIN_W;
        plot_span_t span = {HIST_H - height, HIST_H};
        if (transition) {
            /* The collecting message can overlap several new bars. */
            for (unsigned k = 0; k < HIST_BIN_W; k++)
                plot_update(x + k, false, k + 1 < HIST_BIN_W ? span : (plot_span_t){0},
                            &overlay, true, th, repaint);
        } else {
            unsigned prev = picture->spans[x].top;
            if (span.top == prev) continue;
            bool grow = span.top < prev;
            lcd_fill_rect(HIST_X + x, HIST_Y + (grow ? span.top : prev),
                          HIST_BIN_W - 1, grow ? prev - span.top : span.top - prev,
                          grow ? th->ch1 : th->background);
            for (unsigned k = 0; k + 1 < HIST_BIN_W; k++) picture->spans[x+k] = span;
        }
    }
    if (transition) {
        lcd_fill_rect(HIST_X, HIST_Y + HIST_H, HIST_W, 1, ready ? th->grid_center : th->background);
        if (picture) {
            picture->histogram = ready;
            picture->overlay = overlay;
        }
    }
    fmt_float(buf, sizeof buf, hist_min_val, 1);
    meter_field(FIELD_LEFT, HIST_X, HIST_Y + HIST_H + 2, false, ready ? buf : "",
                th->text_secondary, &font_small, repaint);
    fmt_float(buf, sizeof buf, hist_max_val, 1);
    meter_field(FIELD_RIGHT, HIST_X + HIST_W, HIST_Y + HIST_H + 2, true, ready ? buf : "",
                th->text_secondary, &font_small, repaint);
}
