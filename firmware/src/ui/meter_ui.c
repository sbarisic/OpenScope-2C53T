/*
 * OpenScope 2C53T - Multimeter UI
 *
 * 11 local sub-modes mapped onto the recovered stock DMM selector families.
 * Current ranges and the capacitance/temperature split are local UI policy
 * over shared stock slots until additional stock/runtime evidence proves a
 * narrower hardware selector. uA is intentionally absent from this UI/submode
 * surface: no recovered stock selector, formatter path, or safe live trace
 * proves a microamp frontend/range yet.
 *   0: DC Voltage      1: AC Voltage      2: DC mA
 *   3: DC A            4: AC mA           5: AC A
 *   6: Resistance      7: Continuity      8: Diode
 *   9: Capacitance     10: Temperature
 *
 * Graph and Stats retain the previous plot and numeric fields between
 * updates. PRM opens the View picker.
 */

#include "ui.h"
#include "meter_interlock.h"
#include "audio_ui.h"
#include "fmt_float.h"
#include "lcd.h"
#include "font.h"
#include "font_blend.h"
#include "theme.h"
#include "meter_data.h"
#include "meter_autoselect.h"
#include "continuity_buzzer.h"
#include "softkey.h"
#include "fuse_table.h"
#include "fuse_model.h"
#include "FreeRTOS.h"
#include <stdio.h>
#include "fpga.h"
#include "meter_voltage_wave.h"
#include "shared_mem.h"
#include "at32f403a_407.h"
#include <string.h>

/* Layout constants */
#define METER_TOP       18          /* Below status bar */
#define METER_BOTTOM    SOFTKEY_BAR_Y      /* above the softkey bar */
#define UNIT_X          248         /* Right side for units */

/* Strip chart constants */
#define CHART_X         10
#define CHART_Y         88          /* frame at 87, under the Min/Max line (72..83); at 80
                                     * the frame ran through it (fixed 2026-12-21) */
#define CHART_W         300
#define CHART_H         100         /* labels below end at y=202, clear of the softkey bar (210) */
#define CHART_SAMPLES   300         /* One sample per pixel column */

/* ═══════════════════════════════════════════════════════════════════
 * Meter mode descriptor table
 * ═══════════════════════════════════════════════════════════════════ */

typedef struct {
    const char *name;           /* Short name for status bar */
    const char *unit;           /* Display unit (V, mA, A, etc.) */
    const char *ac_dc;          /* "DC", "AC", or "" */
    const char *range_label;    /* Auto range label */
    const char *demo_value;     /* Demo reading string */
    float       demo_bar_pct;   /* Bar graph fill fraction */
    float       bar_max;        /* Full-scale value for bar */
    const char *bar_max_label;  /* Label at right end of bar */
    const char *symbol;         /* Extra symbol (e.g., "~" for AC, diode) */
} meter_mode_info_t;

static const meter_mode_info_t meter_modes[METER_SUBMODE_COUNT] = {
    /* 0: DC Voltage */
    { "DC Voltage",  "V",    "DC", "Auto DCV",    "13.82",  0.69f,  200.0f,  "Auto",  ""  },
    /* 1: AC Voltage */
    { "AC Voltage",  "V",    "AC", "Auto ACV",    "120.3",  0.60f,  600.0f,  "Auto",  "~" },
    /* 2: DC Current (small) */
    { "DC mA",       "mA",   "DC", "Auto 200mA",  "47.83",  0.24f,  200.0f,  "200mA", ""  },
    /* 3: DC Current (large) */
    { "DC Current",  "A",    "DC", "Auto 10A",    "2.156",  0.22f,  10.0f,   "10A",   ""  },
    /* 4: AC Current (small) */
    { "AC mA",       "mA",   "AC", "Auto 200mA",  "35.12",  0.18f,  200.0f,  "200mA", "~" },
    /* 5: AC Current (large) */
    { "AC Current",  "A",    "AC", "Auto 10A",    "1.832",  0.18f,  10.0f,   "10A",   "~" },
    /* 6: Resistance */
    { "Resistance",  "Ohm",  "",   "Auto resistance",  "4.700",  0.24f,  20.0f,   "20kOhm", ""  },
    /* 7: Continuity */
    { "Continuity",  "Ohm",  "",   "200 Ohm",       "0.3",    0.002f, 200.0f,  "200Ohm",  ""  },
    /* 8: Diode */
    { "Diode",       "V",    "",   "Diode",       "0.623",  0.31f,  2.0f,    "2V",    ""  },
    /* 9: Capacitance */
    { "Capacitance", "nF",   "",   "Auto 200nF",  "103.4",  0.52f,  200.0f,  "200nF", ""  },
    /* 10: Temperature */
    { "Temperature", "C",    "",   "Thermo",      "24.8",   0.25f,  100.0f,  "100C",   ""  },
};

/* ═══════════════════════════════════════════════════════════════════
 * Min / Max / Avg tracking state
 * ═══════════════════════════════════════════════════════════════════ */

static float meter_min_val;
static float meter_max_val;
static float meter_avg_accum, meter_avg_error;
#ifdef DISPLAY_PIPELINE
#include "meter_filter.h"
#include "measure_stats.h"
#include "task.h"
static uint32_t report_cursor, filtered_seq;
static float filtered_value;
static meter_filter_t smoothing;
static bool gap, reading_expired;
#endif
static const char *history_unit;
static int history_decimals = 3;
static uint32_t meter_avg_count;
static uint8_t meter_stats_valid;

/* FPGA frame debug overlay toggle. Default off in release builds.
 * Flip to true from the debugger, a future settings entry, or a
 * button handler to re-enable the three-line RX frame / BCD / f6
 * history strip at the bottom of the meter screen. Used during
 * the low-Ω band-interpretation reverse engineering session
 * (2026-04-04) — see meter_data.c for the band override story. */
static bool meter_debug_overlay = false;

volatile uint32_t meter_screen_draw_count;
volatile uint32_t meter_screen_full_clear_count;
volatile uint32_t meter_screen_partial_clear_count;
volatile uint32_t meter_screen_last_draw_us;
volatile uint32_t meter_screen_max_draw_us;
volatile uint32_t meter_screen_over_budget_count;
volatile uint32_t meter_screen_last_reading_display_update;
volatile uint8_t  meter_screen_last_full_clear;
volatile uint8_t  meter_screen_last_live;
volatile uint8_t  meter_screen_last_continuity_flash;

/* Publish menu and one-based cursor together to the display task.
 * Zero closes either picker. Only OK changes the function or view. */
#define PICK_VIEW 0x80u
static volatile uint8_t picker_choice;
static uint8_t picker_drawn;
static bool       meter_screen_retained_valid;
static uint8_t    meter_screen_last_mode;
static uint8_t    meter_screen_last_layout;
static theme_id_t meter_screen_last_theme;
static bool       meter_screen_last_rel_enabled;
static bool       meter_screen_last_hold_enabled;
static bool       meter_screen_last_hold_locked;
static bool       meter_screen_last_debug_overlay;

#define METER_LCD_FRAME_BUDGET_US 16667U

static uint32_t meter_draw_cycles_now(void)
{
#ifdef EMULATOR_BUILD
    return 0;
#else
    static bool dwt_ready;

    if (!dwt_ready) {
        CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
        /* The display clock may already be timing a frame. */
        if (!(DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk)) DWT->CYCCNT = 0;
        DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
        dwt_ready = true;
    }
    return DWT->CYCCNT;
#endif
}

static void meter_record_draw_time(uint32_t start_cycles, bool full_clear)
{
#ifdef EMULATOR_BUILD
    (void)start_cycles;
    (void)full_clear;
#else
    uint32_t elapsed_cycles = DWT->CYCCNT - start_cycles;
    uint32_t cycles_per_us = system_core_clock / 1000000U;
    if (cycles_per_us == 0U) cycles_per_us = 1U;

    uint32_t elapsed_us = elapsed_cycles / cycles_per_us;
    meter_screen_last_draw_us = elapsed_us;
    if (elapsed_us > meter_screen_max_draw_us) {
        meter_screen_max_draw_us = elapsed_us;
    }
    if (elapsed_us > METER_LCD_FRAME_BUDGET_US) {
        meter_screen_over_budget_count++;
    }
    meter_screen_last_full_clear = full_clear ? 1U : 0U;
#endif
}

void meter_toggle_debug_overlay(void)
{
    meter_debug_overlay = !meter_debug_overlay;
}

/* Strip chart ring buffer */
static float chart_buf[CHART_SAMPLES];
static uint16_t chart_head;         /* Next write position */
static uint16_t chart_count;        /* Number of samples stored */
static float chart_min;             /* Auto-scale range */
static float chart_max;

/* Histogram for stats view (20 bins) */
#define HIST_BINS       20
static uint32_t hist_bins[HIST_BINS];
static float hist_min_val;
static float hist_max_val;
static uint32_t hist_total;

/* Auto-hold stability tracking */
#define HOLD_STABLE_COUNT   5       /* Consecutive stable readings to lock */
#define HOLD_THRESHOLD      0.005f  /* Stability threshold (0.5% of reading) */
static float hold_prev_value;
static uint8_t hold_stable_count;

void meter_reset_minmaxavg(void)
{
#ifdef DISPLAY_PIPELINE
#ifndef METER_LOG
    report_cursor = meter_report_count;
#endif
    smoothing.valid = false;
    gap = reading_expired = false;
#endif
    history_unit = NULL;
    history_decimals = 3;
    meter_stats_valid = 0;
    meter_min_val = 0.0f;
    meter_max_val = 0.0f;
    meter_avg_accum = 0.0f;
    meter_avg_count = 0;

    /* Reset chart */
    chart_head = 0;
    chart_count = 0;
    chart_min = 0.0f;
    chart_max = 0.0f;

    /* Reset histogram */
    memset(hist_bins, 0, sizeof(hist_bins));
    hist_total = 0;

    /* Reset hold stability tracking */
    hold_stable_count = 0;
    meter_hold_locked = false;
}

static void meter_update_stats(float value)
{
    if (!meter_stats_valid) {
        meter_min_val = value;
        meter_max_val = value;
        meter_avg_accum = value;
        meter_avg_error = 0;
        meter_avg_count = 1;
        meter_stats_valid = 1;
    } else {
        if (value < meter_min_val) meter_min_val = value;
        if (value > meter_max_val) meter_max_val = value;
        /* Compensate small additions instead of collapsing the history
         * into a single observation every ten thousand reports. */
        float add = value - meter_avg_error;
        float sum = meter_avg_accum + add;
        meter_avg_error = (sum - meter_avg_accum) - add;
        meter_avg_accum = sum;
        meter_avg_count++;
    }

    /* Add to strip chart */
    chart_buf[chart_head] = value;
    chart_head = (chart_head + 1) % CHART_SAMPLES;
    if (chart_count < CHART_SAMPLES) chart_count++;

    /* Update chart auto-scale */
    if (chart_count == 1) {
        chart_min = value - 1.0f;
        chart_max = value + 1.0f;
    } else {
        if (value < chart_min) chart_min = value - (chart_max - chart_min) * 0.1f;
        if (value > chart_max) chart_max = value + (chart_max - chart_min) * 0.1f;
    }
    /* Prevent zero range */
    if (chart_max - chart_min < 0.01f) {
        chart_min -= 0.5f;
        chart_max += 0.5f;
    }

    /* Auto-hold stability detection */
    if (meter_hold_enabled && !meter_hold_locked) {
        float threshold = (hold_prev_value < 0 ? -hold_prev_value : hold_prev_value) * HOLD_THRESHOLD;
        if (threshold < 0.001f) threshold = 0.001f;
        float diff = value - hold_prev_value;
        if (diff < 0) diff = -diff;

        if (diff < threshold) {
            hold_stable_count++;
            if (hold_stable_count >= HOLD_STABLE_COUNT) {
                meter_hold_locked = true;
                meter_hold_value = value;
            }
        } else {
            hold_stable_count = 0;
        }
        hold_prev_value = value;
    }

    /* Update histogram */
    if (meter_stats_valid && meter_max_val > meter_min_val) {
        float range = meter_max_val - meter_min_val;
        if (range < 0.001f) range = 0.001f;
        int bin = (int)((value - meter_min_val) / range * (HIST_BINS - 1));
        if (bin < 0) bin = 0;
        if (bin >= HIST_BINS) bin = HIST_BINS - 1;
        hist_bins[bin]++;
        hist_total++;
        hist_min_val = meter_min_val;
        hist_max_val = meter_max_val;
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Shared drawing helpers
 * ═══════════════════════════════════════════════════════════════════ */




static bool live_reading_for_mode(const meter_reading_t *reading, uint8_t mode)
{
    return reading->valid &&
           reading->submode == mode &&
           reading->result_class != METER_RESULT_NONE;
}

/* Live unit string: prefer the suffix decoded by meter_data from the
 * current frame only when that frame belongs to the displayed submode.
 * Otherwise stale voltage readings can be relabeled as amps/ohms/Hz while
 * the meter frontend is still settling after a mode change. */
static const char *live_unit(const meter_mode_info_t *m,
                             const meter_reading_t *reading,
                             uint8_t mode)
{
    if (live_reading_for_mode(reading, mode) &&
        reading->unit_suffix != NULL &&
        reading->unit_suffix[0] != '\0') {
        return reading->unit_suffix;
    }
    return m->unit;
}

static bool live_voltage_auto_ac(const meter_reading_t *reading, uint8_t mode)
{
    return mode == 0 &&
           live_reading_for_mode(reading, mode) &&
           reading->aux_freq_hz >= 1.0f;
}

static const char *live_ac_dc(const meter_mode_info_t *m,
                              const meter_reading_t *reading,
                              uint8_t mode)
{
    return live_voltage_auto_ac(reading, mode) ? "AC" : m->ac_dc;
}

static const char *live_symbol(const meter_mode_info_t *m,
                               const meter_reading_t *reading,
                               uint8_t mode)
{
    return live_voltage_auto_ac(reading, mode) ? "~" : m->symbol;
}

static const char *live_range_label(const meter_mode_info_t *m,
                                    const meter_reading_t *reading,
                                    uint8_t mode)
{
    return live_voltage_auto_ac(reading, mode) ? "Auto ACV" : m->range_label;
}

/* Continuity beeps below this many ohms (2026-10-06). Shorted leads read
 * ~0.14 Ohm as a plain resistance, so the chip's own continuity flag alone
 * never fired. Common DMM practice is 10-50 Ohm; the softkey cycles these. */
static const float cont_thresholds[] = { 10.0f, 30.0f, 50.0f, 100.0f };
#define CONT_THRESHOLD_N (sizeof cont_thresholds / sizeof cont_thresholds[0])
/* The final Beep choice after 100 Ohm is Fast. The buzzer task also
 * reads this byte. Like the thresholds, the choice is session-only. */
static volatile uint8_t cont_threshold_idx = CONT_THRESHOLD_N;  /* Fast */

bool meter_continuity_fast(void)
{
    return cont_threshold_idx == CONT_THRESHOLD_N;
}

float meter_continuity_threshold(void)
{
    uint8_t idx = cont_threshold_idx;
    return cont_thresholds[idx < CONT_THRESHOLD_N ? idx : 1];
}

static bool meter_continuity_short_active(const meter_reading_t *reading,
                                          bool has_live_reading,
                                          float current_val)
{
    static uint8_t continuity_latch_frames;

    if (meter_continuity_fast()) {
        continuity_latch_frames = 0;
        return continuity_buzzer_pc3_active();
    }
    if (!has_live_reading) {
        continuity_latch_frames = 0;
        return false;
    }

    if (meter_continuity_is_short(reading, meter_continuity_threshold())) {
        continuity_latch_frames = 8;
        return true;
    }

    if (reading->result_class == METER_RESULT_OVERLOAD ||
        reading->result_class == METER_RESULT_BLANK ||
        reading->result_class == METER_RESULT_NONE) {
        continuity_latch_frames = 0;
        return false;
    }

    /* The live meter sometimes emits one continuity marker followed by a few
     * invalid/ERR frames while settling. Let those coast an already-confirmed
     * short briefly, but never let ERR start or hold the green state forever. */
    if (reading->result_class == METER_RESULT_INVALID &&
        continuity_latch_frames > 0) {
        continuity_latch_frames--;
        return true;
    }

    continuity_latch_frames = 0;
    (void)current_val;
    return false;
}


const char *meter_submode_name(uint8_t submode)
{
    if (submode >= METER_SUBMODE_COUNT) return "???";
    return meter_modes[submode].name;
}

void meter_screen_invalidate(void)
{
    picker_drawn = 0;
    meter_screen_retained_valid = false;
}

bool meter_screen_needs_periodic_redraw(void)
{
    return meter_layout==METER_LAYOUT_AUDIO || meter_debug_overlay || (meter_hold_enabled && !meter_hold_locked);
}

/* Graph and Stats own the same part of the panel and never coexist.
 * Keep the description of the last picture, not a second framebuffer.
 * The only plot state needed per column is a half-open vertical span.
 * The dotted line and the caption can both cover the trace. */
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

static meter_picture_t *picture;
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
    int digits = meter_submode == 6 ? history_decimals : 2;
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
/* ═══════════════════════════════════════════════════════════════════
 * Softkey UI: big reading, limits, instant hold
 * (docs/specs/platform/softkey-ui.md, P1 -- 2026-10-06)
 *
 * Softkeys under the screen: MOVE = Function, SELECT = Min/Max reset (Low in
 * Limits, Rating/threshold in Fuse), TRIGGER = Relative (High in Limits,
 * Show in Fuse), PRM = View.
 * OK = Hold. The Big and Limits views paint every pixel of their area in
 * place each draw -- fixed boxes, opaque text, gaps refilled with the same
 * colour -- so a changing reading never blanks (the once-a-second blink).
 *
 * State the old meter never had (held text, limits, pass/fail counts) lives
 * in one heap block taken on first use: coldtrace's static RAM is full.
 * ═══════════════════════════════════════════════════════════════════ */

typedef struct {
    char        held[16];       /* reading text at the HOLD press */
    const char *held_unit;
    float       lo, hi;         /* limits, in the unit they were set in */
    const char *lim_unit;
    uint8_t     lim_mode;       /* function the limits belong to */
    int8_t      lim_dec;        /* decimals of the reading they came from */
    bool        lim_set;
    uint8_t     lim_active;     /* 0 = Low, 1 = High: what the arrows move */
    uint16_t    pass, fail;
    float       last_fail;
    bool        has_fail;
    uint8_t     verdict;        /* 0 none, 1 pass, 2 fail */
    uint32_t    counted_update; /* display_update_count already judged */
    fuse_input_t fuse;          /* lead cal + settling history (Fuse view) */
} meter_ext_t;

static meter_ext_t *mx;

static const char *display_unit(const meter_mode_info_t *m,
                                const meter_reading_t *r, uint8_t mode)
{
    if (meter_hold_is_on() && mx && mx->held_unit) return mx->held_unit;
    return live_unit(m, r, mode);
}

static meter_ext_t *meter_ext(void)
{
    if (!mx) {
        mx = (meter_ext_t *)pvPortMalloc(sizeof(*mx));
        if (mx) memset(mx, 0, sizeof(*mx));
    }
    return mx;
}

static const char *const meter_short_names[METER_SUBMODE_COUNT] = {
    "DC V", "AC V", "DC mA", "DC A", "AC mA", "AC A",
    "Ohms", "Contin.", "Diode", "Cap.", "Temp",
};

static const char *const meter_view_names[METER_LAYOUT_COUNT] = {
    "Big", "Graph", "Stats", "Fuse", "Limits", "Audio",
};
static const uint8_t meter_view_order[METER_LAYOUT_COUNT] = {
    METER_LAYOUT_BIG, METER_LAYOUT_CHART, METER_LAYOUT_STATS,
    METER_LAYOUT_LIMITS, METER_LAYOUT_FUSE, METER_LAYOUT_AUDIO,
};

static int str_decimals(const char *s)
{
    const char *d = strchr(s, '.');
    if (!d) return 0;
    int n = 0;
    for (d++; *d >= '0' && *d <= '9'; d++) n++;
    return n;
}

static bool str_is_number(const char *s)
{
    bool digit = false;
    for (; *s; s++) {
        if (*s >= '0' && *s <= '9') digit = true;
        else if (*s != '.' && *s != '-' && *s != ' ' && *s != '+') return false;
    }
    return digit;
}

#include "meter_log.h"
#include "meter_observe.inc"

/* Live history can change prefixes while the held number is frozen. */
static float displayed_reference(uint8_t mode, const char *unit)
{
    if (mode == 6 && history_unit && unit)
        return meter_rel_reference * (meter_unit_scale(history_unit) / meter_unit_scale(unit));
    return meter_rel_reference;
}

static float pow10_neg(int dec)
{
    float f = 1.0f;
    while (dec-- > 0) f *= 0.1f;
    return f;
}

/* Unit text in font_unit's glyphs: "kOhm" -> "k@", "uF" -> "`F", "C" -> "^C".
 * False if a character has no glyph (caller falls back to a text font). */
static bool unit_to_glyphs(const char *u, char *out, size_t n)
{
    size_t j = 0;
    if (strcmp(u, "C") == 0) u = "^C";
    for (size_t i = 0; u[i] && j + 1 < n; ) {
        if (strncmp(&u[i], "Ohm", 3) == 0) { out[j++] = '@'; i += 3; continue; }
        out[j++] = (u[i] == 'u') ? '`' : u[i];
        i++;
    }
    out[j] = '\0';
    return font_has_glyphs(out, &font_unit);
}

/* ── Hold (OK) and function stepping ──────────────────────────────── */

void meter_hold_release(void)
{
    meter_hold_enabled = false;
    meter_hold_locked = false;
    hold_stable_count = 0;
    if (mx) mx->held[0] = '\0';
}

bool meter_hold_is_on(void)
{
    return meter_hold_enabled && meter_hold_locked;
}

/* OK: freeze the reading on screen now, or go back to live. (Until
 * 2026-10-06 hold was an auto-hold on TRIGGER that waited for 5 stable
 * readings and showed a grey "hold" meanwhile -- undiscoverable, and its
 * held value was re-printed with 2 decimals, F42.) */
void meter_hold_toggle_now(void)
{
    if (meter_hold_enabled) {
        meter_hold_release();
        scope_show_popup("Live");
        return;
    }
    uint8_t mode = meter_submode < METER_SUBMODE_COUNT ? meter_submode : 0;
    meter_ext_t *e = meter_ext();
    meter_reading_t r;
    if (!e) { scope_show_popup("HOLD: no memory"); return; }
    if (!meter_data_snapshot(&r) || !live_reading_for_mode(&r, mode)) {
        scope_show_popup("HOLD: no reading");
        return;
    }
#ifdef DISPLAY_PIPELINE
    filtered_reading(&r);
    if (!str_is_number(r.display_str)) { scope_show_popup("HOLD: no reading"); return; }
#endif
    format_resistance(&r);
    strncpy(e->held, r.display_str, sizeof(e->held) - 1);
    e->held[sizeof(e->held) - 1] = '\0';
    e->held_unit = live_unit(&meter_modes[mode], &r, mode);
    meter_hold_value = r.value;
    meter_hold_enabled = true;
    meter_hold_locked = true;
    scope_show_popup("HOLD");
}

void guard_commit(uint8_t m)
{
#ifdef DISPLAY_PIPELINE
    report_cursor=meter_report_count;
#endif
    meter_screen_invalidate();
    if (meter_layout==METER_LAYOUT_FUSE && m!=0) meter_layout=METER_LAYOUT_BIG;
    if (meter_layout==METER_LAYOUT_AUDIO && !audio_supported(m)) meter_layout=METER_LAYOUT_BIG;
    meter_submode = m;
    meter_reset_minmaxavg();
    meter_hold_release();
    if (meter_rel_enabled) meter_toggle_relative();     /* a reference in another function means nothing */
}
static void meter_function_set(uint8_t m)
{
#ifdef CH1_STREAM
    (void)guard_request(m,0);
#else
    guard_commit(m);
    fpga_request_meter_mode(meter_submode);
#endif
}

#ifdef METER_LOG
void meter_apply_function(uint8_t m)
{
    meter_function_set(m);
}
#endif

void meter_function_step(int8_t dir)
{
    uint8_t m = meter_submode < METER_SUBMODE_COUNT ? meter_submode : 0;
    if (dir > 0) m = (uint8_t)((m + 1) % METER_SUBMODE_COUNT);
    else         m = (m == 0) ? (uint8_t)(METER_SUBMODE_COUNT - 1) : (uint8_t)(m - 1);
    ui_popup_overlay_cancel();
    picker_choice=m+1;
}

/* ── Limits (pass/fail) ───────────────────────────────────────────── */

static bool limits_init_from_reading(meter_ext_t *e)
{
    uint8_t mode = meter_submode < METER_SUBMODE_COUNT ? meter_submode : 0;
    meter_reading_t r;
    if (!meter_data_snapshot(&r) || !live_reading_for_mode(&r, mode) ||
        !str_is_number(r.display_str))
        return false;
    format_resistance(&r);
    int dec = str_decimals(r.display_str);
    float v = r.value;
    float a = (v < 0 ? -v : v) * 0.05f;
    float q = pow10_neg(dec);
    if (a < 10.0f * q) a = 10.0f * q;
    e->lo = v - a;
    e->hi = v + a;
    e->lim_unit = live_unit(&meter_modes[mode], &r, mode);
    e->lim_mode = mode;
    e->lim_dec = (int8_t)dec;
    e->lim_set = true;
    e->pass = e->fail = 0;
    e->has_fail = false;
    e->verdict = 0;
    return true;
}

static bool limits_valid_now(const meter_ext_t *e)
{
    return e && e->lim_set && e->lim_mode == meter_submode;
}

/* UP/DOWN in the Limits view: move the active limit by one count of the
 * digit before last of the reading it came from. */
void meter_limits_nudge(int8_t dir)
{
    meter_ext_t *e = meter_ext();
    if (!limits_valid_now(e)) {
        if (!e || !limits_init_from_reading(e)) { scope_show_popup("Limits: no reading"); return; }
    }
    float step = pow10_neg(e->lim_dec) * 10.0f;
    if (e->lim_active == 0) {
        e->lo += dir * step;
        if (e->lo > e->hi) e->lo = e->hi;
    } else {
        e->hi += dir * step;
        if (e->hi < e->lo) e->hi = e->lo;
    }
    e->pass = e->fail = 0;
    e->has_fail = false;
    e->verdict = 0;
}

/* Limits stay in the unit used to set them even across a prefix change. */
static float limit_value(const meter_reading_t *r, const meter_ext_t *e)
{
    if (r->submode != 6) return r->value;
    return r->value * (meter_unit_scale(r->unit_suffix) / meter_unit_scale(e->lim_unit));
}

static void limit_press(uint8_t which)
{
    meter_ext_t *e = meter_ext();
    char b[24], v[12];
    if (!e) { scope_show_popup("Limits: no memory"); return; }
    if (!limits_valid_now(e)) {
        if (!limits_init_from_reading(e)) { scope_show_popup("Limits: no reading"); return; }
        e->lim_active = which;
        scope_show_popup("Limits set: reading +/-5%");
        return;
    }
    if (e->lim_active != which) {
        e->lim_active = which;
        snprintf(b, sizeof b, "Arrows: %s", which ? "High" : "Low");
        scope_show_popup(b);
        return;
    }
    /* Second press on the active limit: snap it to the reading. */
    uint8_t mode = meter_submode < METER_SUBMODE_COUNT ? meter_submode : 0;
    meter_reading_t r;
    if (!meter_data_snapshot(&r) || !live_reading_for_mode(&r, mode) ||
        !str_is_number(r.display_str)) {
        scope_show_popup("Limits: no reading");
        return;
    }
    r.value = limit_value(&r, e);
    if (which) { e->hi = r.value; if (e->lo > e->hi) e->lo = e->hi; }
    else       { e->lo = r.value; if (e->hi < e->lo) e->hi = e->lo; }
    e->pass = e->fail = 0;
    e->has_fail = false;
    fmt_float(v, sizeof v, r.value, e->lim_dec);
    snprintf(b, sizeof b, "%s = %s", which ? "High" : "Low", v);
    scope_show_popup(b);
}

/* Judge each new reading once while the Limits view is up. */
static void limits_judge(const meter_reading_t *r, bool live, const char *unit)
{
    meter_ext_t *e = mx;
    if (!limits_valid_now(e)) return;
    if (!live || meter_hold_is_on() || !str_is_number(r->display_str) ||
        (r->submode != 6 && unit != e->lim_unit)) {
        e->verdict = 0;
        return;
    }
    if (r->display_update_count == e->counted_update) return;
    e->counted_update = r->display_update_count;
    float value = limit_value(r, e);
    if (value >= e->lo && value <= e->hi) {
        e->verdict = 1;
        if (e->pass < 0xFFFF) e->pass++;
    } else {
        e->verdict = 2;
        if (e->fail < 0xFFFF) e->fail++;
        e->last_fail = value;
        e->has_fail = true;
    }
}

/* ── Drawing helpers ──────────────────────────────────────────────── */

#define BIG_BADGE_Y   (METER_TOP + 3)
#define BIG_READ_Y    (METER_TOP + 22)
#define BIG_UNIT_Y    (BIG_READ_Y + 76)
#define BIG_SUB_Y     (BIG_UNIT_Y + 48)
#define BIG_RIGHT     308

static uint16_t draw_badge(uint16_t x, uint16_t y, const char *t,
                           uint16_t fg, uint16_t fill, uint16_t area_bg)
{
    uint16_t w = font_string_width(t, &font_small) + 8;
    font_draw_string_box(x, y, w, t, fg, fill, &font_small, FONT_ALIGN_CENTER);
    lcd_fill_rect(x + w, y, 4, font_small.height, area_bg);
    return w + 4;
}

static void draw_badge_row(uint16_t y, uint16_t bg, const theme_t *th)
{
    uint16_t x = 4;
    lcd_fill_rect(0, y, 4, font_small.height, bg);
    if (meter_hold_is_on())
        x += draw_badge(x, y, "HOLD", th->background, th->warning, bg);
    if (meter_rel_enabled)
        x += draw_badge(x, y, "REL", th->background, th->highlight, bg);
    if (meter_autoselect_is_running())
        x += draw_badge(x, y, "AUTO", th->background, th->highlight, bg);
    if (x < LCD_WIDTH) lcd_fill_rect(x, y, LCD_WIDTH - x, font_small.height, bg);
}

/* Text in a band of height `band`, the font centred vertically in it;
 * every pixel of the band written once. */
static void draw_band_text(uint16_t x, uint16_t y, uint16_t w, uint16_t band,
                           const char *t, uint16_t fg, uint16_t bg,
                           const font_t *f, uint8_t align)
{
    uint16_t top = (band > f->height) ? (uint16_t)((band - f->height) / 2) : 0;
    if (top) lcd_fill_rect(x, y, w, top, bg);
    font_draw_string_box(x, y + top, w, t, fg, bg, f, align);
    uint16_t used = top + f->height;
    if (band > used) lcd_fill_rect(x, y + used, w, band - used, bg);
}

static void draw_unit_line(uint16_t x, uint16_t y, uint16_t w, const char *unit,
                           const char *acdc, uint16_t fg, uint16_t bg,
                           uint8_t align)
{
    char g[16], t[20];
    if (unit_to_glyphs(unit, g, sizeof g)) {
        snprintf(t, sizeof t, acdc[0] ? "%s %s" : "%s", g, acdc);
        draw_band_text(x, y, w, font_unit.height, t, fg, bg, &font_unit, align);
    } else {
        snprintf(t, sizeof t, acdc[0] ? "%s %s" : "%s", unit, acdc);
        draw_band_text(x, y, w, font_unit.height, t, fg, bg, &font_large, align);
    }
}

/* ── Big view ─────────────────────────────────────────────────────── */

static void draw_meter_big(const meter_mode_info_t *m, uint8_t mode,
                           const meter_reading_t *r, bool live,
                           const char *value_str, uint16_t bg, bool repaint)
{
    /* The LCD retains the pixels. Only remember the text that produced them.
     * Unit and AC/DC labels point to static strings from the parser/mode table.
     * A structural clear already filled every gap between the fields. */
    static struct {
        char value[sizeof r->display_str];
        char sub[48];
        const char *unit, *acdc;
        bool huge, auto_on;
    } last;
    const theme_t *th = theme_get();
    uint16_t fg = (bg == th->background) ? th->text_primary : th->background;
    uint16_t secondary = (bg == th->background) ? th->text_secondary : th->background;
    const char *unit = display_unit(m, r, mode);
    const char *acdc = live_ac_dc(m, r, mode);
    char sub[sizeof last.sub];

    bool auto_on = meter_autoselect_is_running();
    if (repaint || auto_on != last.auto_on) {
        draw_badge_row(BIG_BADGE_Y, bg, th);
        last.auto_on = auto_on;
    }

    if (repaint || strcmp(value_str, last.value)) {
        bool huge = font_has_glyphs(value_str, &font_huge);
        if (huge) {
            font_update_string_box(0, BIG_READ_Y, BIG_RIGHT,
                                   !repaint && last.huge ? last.value : NULL,
                                   value_str, fg, bg, &font_huge, FONT_ALIGN_RIGHT);
            if (!last.huge)
                lcd_fill_rect(BIG_RIGHT, BIG_READ_Y, LCD_WIDTH - BIG_RIGHT, font_huge.height, bg);
        } else {
            draw_band_text(0, BIG_READ_Y, LCD_WIDTH, font_huge.height, value_str,
                           fg, bg, &font_large, FONT_ALIGN_CENTER);
        }
        last.huge = huge;
        strcpy(last.value, value_str);
    }

    if (repaint || last.unit != unit || last.acdc != acdc) {
        draw_unit_line(4, BIG_UNIT_Y, BIG_RIGHT - 4, unit, acdc, secondary, bg, FONT_ALIGN_RIGHT);
        last.unit = unit;
        last.acdc = acdc;
    }

    /* One quiet line: relative reference, continuity verdict, or min/max. */
    sub[0] = '\0';
    int dec = str_decimals(live ? r->display_str : value_str);
    if (mode == 6 && meter_stats_valid) dec = history_decimals;
    if (mode == 6 && meter_hold_is_on()) dec = str_decimals(value_str);
    if (mode == 6 && live && r->result_class == METER_RESULT_OVERLOAD && !meter_hold_is_on()) {
        snprintf(sub, sizeof sub, "Open or over range");
    } else if (meter_rel_enabled) {
        char v[16];
        fmt_float(v, sizeof v, displayed_reference(mode, unit), dec);
        snprintf(sub, sizeof sub, "Relative to %s %s", v, unit);
    } else if (mode == 7 && meter_continuity_fast()) {
        /* No pulses can also mean an absent BUZ connection. Never infer
         * an open circuit from silence. The digits still show resistance. */
        snprintf(sub, sizeof sub, "Fast %s  Breaks %lu", meter_screen_last_continuity_flash
                 ? "contact" : "waiting",(unsigned long)audio_status().breaks);
    } else if (mode == 7 && live) {
        snprintf(sub, sizeof sub, "%s  (beeps below %d Ohm)",
                 meter_screen_last_continuity_flash ? "SHORT" : "OPEN",
                 (int)meter_continuity_threshold());
    } else if (mode == 6 && meter_hold_is_on()) {
        snprintf(sub, sizeof sub, "Press OK to resume");
    } else if (meter_stats_valid) {
        char a[16], b[16];
        fmt_float(a, sizeof a, meter_min_val, dec);
        fmt_float(b, sizeof b, meter_max_val, dec);
        snprintf(sub, sizeof sub, "Min %s    Max %s", a, b);
    }
    if (repaint || strcmp(sub, last.sub)) {
        font_update_string_box(0, BIG_SUB_Y, LCD_WIDTH, repaint ? NULL : last.sub,
                               sub, secondary, bg, &font_medium, FONT_ALIGN_CENTER);
        strcpy(last.sub, sub);
    }
}

/* ── Limits view ──────────────────────────────────────────────────── */

#define LIM_READ_Y   (METER_TOP + 20)
#define LIM_BOX_X    216
#define LIM_BOX_W    100
#define LIM_BOX_H    46
#define LIM_BAR_Y    (LIM_READ_Y + 58)
#define LIM_BAR_H    14
#define LIM_BAR_X    16
#define LIM_BAR_W    288
#define LIM_LBL_Y    (LIM_BAR_Y + LIM_BAR_H + 4)
#define LIM_CNT_Y    (LIM_LBL_Y + 22)
#define LIM_LAST_Y   (LIM_CNT_Y + 24)

static void draw_meter_limits(const meter_mode_info_t *m, uint8_t mode,
                              const meter_reading_t *r, bool live,
                              const char *value_str)
{
    const theme_t *th = theme_get();
    uint16_t bg = th->background;
    const char *unit = display_unit(m, r, mode);
    meter_ext_t *e = mx;
    bool ok = limits_valid_now(e);
    char t[40], a[16], b[16];

    limits_judge(r, live, unit);

    lcd_fill_rect(0, METER_TOP, LCD_WIDTH, BIG_BADGE_Y - METER_TOP, bg);
    draw_badge_row(BIG_BADGE_Y, bg, th);
    lcd_fill_rect(0, BIG_BADGE_Y + font_small.height, LCD_WIDTH,
                  LIM_READ_Y - (BIG_BADGE_Y + font_small.height), bg);

    /* Reading + unit, left of the verdict box */
    const font_t *rf = font_has_glyphs(value_str, &font_xlarge) ? &font_xlarge : &font_large;
    draw_band_text(0, LIM_READ_Y, 170, LIM_BOX_H, value_str, th->text_primary, bg, rf, FONT_ALIGN_RIGHT);
    draw_band_text(170, LIM_READ_Y, 46, LIM_BOX_H, unit, th->text_secondary, bg, &font_medium, FONT_ALIGN_CENTER);

    /* Verdict box */
    uint8_t vd = ok ? e->verdict : 0;
    uint16_t vbg = vd == 1 ? th->success : vd == 2 ? th->warning : th->grid_center;
    const char *vt = vd == 1 ? "PASS" : vd == 2 ? "FAIL" : (ok ? "---" : "SET");
    draw_band_text(LIM_BOX_X, LIM_READ_Y, LIM_BOX_W, LIM_BOX_H, vt, th->background, vbg, &font_large, FONT_ALIGN_CENTER);
    lcd_fill_rect(LIM_BOX_X + LIM_BOX_W, LIM_READ_Y, LCD_WIDTH - (LIM_BOX_X + LIM_BOX_W), LIM_BOX_H, bg);
    lcd_fill_rect(0, LIM_READ_Y + LIM_BOX_H, LCD_WIDTH, LIM_BAR_Y - (LIM_READ_Y + LIM_BOX_H), bg);

    /* Bar: [lo - span/4, hi + span/4], pass zone between, a marker at the value */
    lcd_fill_rect(0, LIM_BAR_Y, LIM_BAR_X, LIM_BAR_H, bg);
    lcd_fill_rect(LIM_BAR_X + LIM_BAR_W, LIM_BAR_Y, LCD_WIDTH - (LIM_BAR_X + LIM_BAR_W), LIM_BAR_H, bg);
    if (ok) {
        float span = e->hi - e->lo;
        if (span <= 0.0f) span = pow10_neg(e->lim_dec) * 10.0f;
        float x0 = e->lo - span * 0.25f, x1 = e->hi + span * 0.25f;
        int lo_x = (int)((e->lo - x0) / (x1 - x0) * LIM_BAR_W);
        int hi_x = (int)((e->hi - x0) / (x1 - x0) * LIM_BAR_W);
        int mk = -10;
        if (live && str_is_number(r->display_str) && !meter_hold_is_on()) {
            float pos = (limit_value(r, e) - x0) / (x1 - x0) * LIM_BAR_W;
            mk = pos < 0 ? 0 : pos > LIM_BAR_W - 3 ? LIM_BAR_W - 3 : (int)pos;
        }
        for (int i = 0; i < LIM_BAR_W; i++) {
            uint16_t c = (i >= mk && i < mk + 3) ? th->text_primary
                       : (i >= lo_x && i <= hi_x) ? th->success : th->grid;
            lcd_fill_rect((uint16_t)(LIM_BAR_X + i), LIM_BAR_Y, 1, LIM_BAR_H, c);
        }
    } else {
        lcd_fill_rect(LIM_BAR_X, LIM_BAR_Y, LIM_BAR_W, LIM_BAR_H, th->grid);
    }
    lcd_fill_rect(0, LIM_BAR_Y + LIM_BAR_H, LCD_WIDTH, LIM_LBL_Y - (LIM_BAR_Y + LIM_BAR_H), bg);

    /* Limit labels; the one the arrows move is highlighted */
    if (ok) {
        fmt_float(a, sizeof a, e->lo, e->lim_dec);
        fmt_float(b, sizeof b, e->hi, e->lim_dec);
    } else {
        strcpy(a, "--"); strcpy(b, "--");
    }
    snprintf(t, sizeof t, "Low %s", a);
    font_draw_string_box(0, LIM_LBL_Y, 160, t,
                         (ok && e->lim_active == 0) ? th->highlight : th->text_secondary,
                         bg, &font_medium, FONT_ALIGN_CENTER);
    snprintf(t, sizeof t, "High %s", b);
    font_draw_string_box(160, LIM_LBL_Y, 160, t,
                         (ok && e->lim_active == 1) ? th->highlight : th->text_secondary,
                         bg, &font_medium, FONT_ALIGN_CENTER);
    lcd_fill_rect(0, LIM_LBL_Y + font_medium.height, LCD_WIDTH, LIM_CNT_Y - (LIM_LBL_Y + font_medium.height), bg);

    if (ok) snprintf(t, sizeof t, "Pass %u     Fail %u", (unsigned)e->pass, (unsigned)e->fail);
    else    snprintf(t, sizeof t, "Press Low or High to set limits");
    font_draw_string_box(0, LIM_CNT_Y, LCD_WIDTH, t, th->text_primary, bg, &font_medium, FONT_ALIGN_CENTER);
    lcd_fill_rect(0, LIM_CNT_Y + font_medium.height, LCD_WIDTH, LIM_LAST_Y - (LIM_CNT_Y + font_medium.height), bg);

    t[0] = '\0';
    if (ok && strcmp(unit, e->lim_unit) && live)
        snprintf(t, sizeof t, "Range changed: limits are in %s", e->lim_unit);
    else if (ok && e->has_fail) {
        fmt_float(a, sizeof a, e->last_fail, e->lim_dec);
        snprintf(t, sizeof t, "Last fail %s %s", a, e->lim_unit);
    }
    font_draw_string_box(0, LIM_LAST_Y, LCD_WIDTH, t, th->text_secondary, bg, &font_medium, FONT_ALIGN_CENTER);
    lcd_fill_rect(0, LIM_LAST_Y + font_medium.height, LCD_WIDTH, METER_BOTTOM - (LIM_LAST_Y + font_medium.height), bg);
}

/* ── Softkey tables ───────────────────────────────────────────────── */

static void skv_function(char *b, uint8_t n)
{
    uint8_t m = meter_submode < METER_SUBMODE_COUNT ? meter_submode : 0;
    snprintf(b, n, "%s", meter_short_names[m]);
}
/* Column-major order. Fuse is the last cell and remains visible even
 * when the current measurement excludes it from navigation. */
#define PICK_TOP  (METER_TOP + 26)

static unsigned picker_rows(bool view)
{
    return ((view ? METER_LAYOUT_COUNT : METER_SUBMODE_COUNT) + 1) / 2;
}

static bool view_allowed(unsigned i)
{
    unsigned v=meter_view_order[i];
    return v==METER_LAYOUT_FUSE ? meter_submode==0 :
           v!=METER_LAYOUT_AUDIO || audio_supported(meter_submode);
}

static unsigned picker_index(uint8_t choice)
{
    return (choice & ~PICK_VIEW) - 1;
}

bool meter_picker_active(void) { return picker_choice != 0; }
void meter_picker_cancel(void) { picker_choice = 0; monitor_cancel(); }

/* AUTO can still be restoring the original function when View opens. */
bool meter_picker_needs_refresh(void)
{
#ifdef CH1_STREAM
    if (guard_active()) {
        static uint32_t previous;
        uint32_t now=xTaskGetTickCount();
        if (now-previous>=100) { previous=now; return true; }
        return false;
    }
#endif
    return picker_drawn != picker_choice || (picker_drawn && meter_screen_last_mode != meter_submode);
}

void meter_browse(void)
{
    ui_popup_overlay_cancel();
    picker_choice = (meter_submode < METER_SUBMODE_COUNT ? meter_submode : 0) + 1;
}

static void skp_function(void) {meter_browse();}

static void skp_view(void)
{
    ui_popup_overlay_cancel();
    unsigned n = METER_LAYOUT_COUNT, i = 0;
    while (i < n && meter_view_order[i] != meter_layout) ++i;
    picker_choice = PICK_VIEW | (i < n ? i + 1 : 1);
}

static void apply_view(uint8_t layout)
{
    if (layout == meter_layout) return;
    if (layout==METER_LAYOUT_AUDIO && meter_rel_enabled) meter_toggle_relative();
    meter_layout = layout;
    if (layout == METER_LAYOUT_LIMITS) {
        meter_ext_t *e = meter_ext();
        if (e && !limits_valid_now(e)) (void)limits_init_from_reading(e);
    }
}

void meter_picker_key(button_id_t button)
{
    uint8_t choice = picker_choice;
    if (!choice) return;
    bool view = choice & PICK_VIEW;
    unsigned rows = picker_rows(view);
    unsigned count = view ? METER_LAYOUT_COUNT : METER_SUBMODE_COUNT;
    unsigned m = picker_index(choice);
    unsigned first = m < rows ? 0 : rows;
    unsigned last = first ? count - 1 : rows - 1;
    switch (button) {
    case BTN_UP:   m = m == first ? last : m - 1; break;
    case BTN_DOWN: m = m >= last ? first : m + 1; break;
    case BTN_LEFT:
    case BTN_RIGHT:
        m = first ? m - rows : m + rows;
        if (m >= count) m = count - 1;
        break;
    case BTN_OK:
        if (meter_autoselect_is_running()) return; /* AUTO is restoring the previous mode */
        if (m >= count || (view && !view_allowed(m))) return;
        if (view) apply_view(meter_view_order[m]);
        else if (m != meter_submode) meter_function_set((uint8_t)m);
        meter_picker_cancel();
        return;
    case BTN_MENU:
    case BTN_MOVE:
    case BTN_PRM:
        if (button == BTN_MENU || button == (view ? BTN_PRM : BTN_MOVE))
            meter_picker_cancel();
        return;
    default:
        return; /* never operate a hidden meter control */
    }
    while (view && !view_allowed(m)) {
        if (button!=BTN_DOWN) m=m==rows ? count-1 : m-1;
        else m=m>=count-1 ? rows : m+1;
    }
    picker_choice = (choice & PICK_VIEW) | (m + 1);
}

static const char *picker_name(unsigned m)
{
    /* Distinguish the A and mA inputs without relying on range limits. */
    switch (m) {
    case 2: return "DC Current (mA)";
    case 3: return "DC Current (A)";
    case 4: return "AC Current (mA)";
    case 5: return "AC Current (A)";
    default: return meter_submode_name((uint8_t)m);
    }
}

static void picker_cell(bool view, unsigned m, bool selected, const theme_t *th)
{
    const unsigned rows = picker_rows(view);
    const unsigned step = (METER_BOTTOM - PICK_TOP) / rows;
    const unsigned w = LCD_WIDTH / 2 - 10;
    const unsigned x = 6 + (m / rows) * (LCD_WIDTH / 2 - 2);
    const unsigned y = PICK_TOP + (m % rows) * step;
    const bool disabled = view && !view_allowed(m);
    const char *label = view ? meter_view_names[meter_view_order[m]] : picker_name(m);
    if (disabled) selected = false;
    uint16_t bg = selected ? th->highlight : th->status_bar_bg;
    uint16_t fg = selected ? th->background : th->text_primary;
    lcd_fill_rect(x, y, 9, step - 3, bg);
    draw_band_text(x + 9, y, w - 9, step - 3, disabled ? (meter_view_order[m]==METER_LAYOUT_FUSE?"Fuse (DC V only)":"Audio (V/Ohm)") : label,
                   disabled ? th->text_secondary : fg, bg, &font_medium, FONT_ALIGN_LEFT);
}

static void draw_meter_picker(uint8_t choice, const theme_t *th)
{
    bool view = choice & PICK_VIEW;
    unsigned index = picker_index(choice);
    uint8_t mode = meter_submode;
    if (!picker_drawn || ((picker_drawn ^ choice) & PICK_VIEW) || meter_screen_last_mode != mode) {
        meter_screen_last_mode = mode;
        lcd_fill_rect(0, METER_TOP, LCD_WIDTH, METER_BOTTOM - METER_TOP, th->background);
        font_draw_string(7, METER_TOP + 3, view ? "Meter view" : "Meter function",
                         th->text_primary, th->background, &font_medium);
        char active[32];
        uint8_t layout = meter_layout;
        snprintf(active, sizeof active, "Active: %s", view ?
                 meter_view_names[layout < METER_LAYOUT_COUNT ? layout : 0] : picker_name(mode));
#ifdef CH1_STREAM
        if(!view) snprintf(active,sizeof active,"%s",guard_config_fault?"Settings fault":
                           guard_enabled?"Checks on (test)":"Checks off");
#endif
        font_draw_string_right(LCD_WIDTH - 7, METER_TOP + 5, active, th->highlight, th->background, &font_small);
        unsigned count = view ? METER_LAYOUT_COUNT : METER_SUBMODE_COUNT;
        for (unsigned m = 0; m < count; ++m)
            picker_cell(view, m, m == index, th);
    } else if (picker_drawn != choice) {
        picker_cell(view, picker_index(picker_drawn), false, th);
        picker_cell(view, index, true, th);
    }
    picker_drawn = choice;
    meter_screen_retained_valid = false;
}

static void draw_picker_help(bool view)
{
    const theme_t *th = theme_get();
    uint16_t y = SOFTKEY_BAR_Y + (SOFTKEY_BAR_H - font_small.height) / 2;
    lcd_fill_rect(0, SOFTKEY_BAR_Y, LCD_WIDTH, SOFTKEY_BAR_H, th->status_bar_bg);
    font_draw_string(7, y, view ? "PRM  Back" : "MOVE  Back", th->text_primary, th->status_bar_bg, &font_small);
    font_draw_string_center(LCD_WIDTH / 2, y, "Arrows  Navigate", th->text_primary, th->status_bar_bg, &font_small);
    font_draw_string_right(LCD_WIDTH - 7, y, "OK  Select", th->text_primary, th->status_bar_bg, &font_small);
}

static void skv_reset(char *b, uint8_t n) { snprintf(b, n, "Min/Max"); }
static void skp_reset(void) { meter_reset_minmaxavg(); scope_show_popup("Min/Max reset"); }

static void skv_rel(char *b, uint8_t n) { snprintf(b, n, "%s", meter_rel_enabled ? "On" : "Off"); }
static bool ska_rel(void) { return meter_rel_enabled; }
static void skp_rel(void)
{
    meter_toggle_relative();
    scope_show_popup(meter_rel_enabled ? "Relative: On" : "Relative: Off");
}

static void skv_view(char *b, uint8_t n)
{
    snprintf(b, n, "%s", meter_view_names[meter_layout < METER_LAYOUT_COUNT ? meter_layout : 0]);
}

static void skv_low(char *b, uint8_t n)
{
    if (limits_valid_now(mx)) fmt_float(b, n, mx->lo, mx->lim_dec);
    else snprintf(b, n, "--");
}
static void skv_high(char *b, uint8_t n)
{
    if (limits_valid_now(mx)) fmt_float(b, n, mx->hi, mx->lim_dec);
    else snprintf(b, n, "--");
}
static bool ska_low(void)  { return limits_valid_now(mx) && mx->lim_active == 0; }
static bool ska_high(void) { return limits_valid_now(mx) && mx->lim_active == 1; }
static void skp_low(void)  { limit_press(0); }
static void skp_high(void) { limit_press(1); }

static void skv_fuse_type(char *b, uint8_t n)
{
    snprintf(b, n, "%s", fuse_type_names[fuse_type < FUSE_TYPE_COUNT ? fuse_type : 0]);
}
static void skp_fuse_type(void) { fuse_next_type(); }
static void skv_fuse_show(char *b, uint8_t n)
{
    static const char *const v[FUSE_VIEW_COUNT] = { "Detail", "Table", "Scan", "Types" };
    snprintf(b, n, "%s", v[fuse_view < FUSE_VIEW_COUNT ? fuse_view : 0]);
}
static void skp_fuse_show(void) { fuse_cycle_view(); }
static void skv_fuse_rating(char *b, uint8_t n)
{
    const fuse_table_t *t = &fuse_tables[fuse_type < FUSE_TYPE_COUNT ? fuse_type : 0];
    char l[8];
    fuse_rating_label(t->entries[fuse_rating_idx < t->count ? fuse_rating_idx : 0].rating_amps,
                      l, sizeof l);
    snprintf(b, n, "%s A", l);
}
static bool ska_arrows(void) { return true; }          /* UP/DOWN adjust this key */
static void skp_fuse_rating(void) { fuse_rating_press(); }
static void skv_fuse_thresh(char *b, uint8_t n)
{
    int t = (int)(fuse_scan_threshold_mv * 10.0f + 0.5f);
    snprintf(b, n, "%d.%d mV", t / 10, t % 10);
}
static void skp_fuse_thresh(void) { fuse_threshold_press(); }

/* The settling window, from the meter's own frame history: the view only
 * redraws when the shown value changes (~1/s for a steady reading), so
 * sampling at redraws never filled the window and Cal leads refused a
 * rock-steady short. */
static void fuse_input_refresh(fuse_input_t *f)
{
    float rec[FUSE_STEADY_N];
    uint8_t n = meter_data_recent_dc_mv(rec, FUSE_STEADY_N);
    fuse_input_clear(f);
    while (n) fuse_input_push(f, rec[--n]);             /* oldest first */
}

/* Cal leads: the offset the shorted leads read, taken off every drop. Unit
 * #1 reads -0.9 mV shorted -- a phantom 114 mA DRAW on a 10 A ATO (F47). */
static void fmt_cal(char *b, uint8_t n, float mv)
{
    int v = (int)(mv * 100.0f + (mv < 0 ? -0.5f : 0.5f));
    int a = v < 0 ? -v : v;
    snprintf(b, n, "%s%d.%02d mV", v < 0 ? "-" : "", a / 100, a % 100);
}
static void skv_fuse_cal(char *b, uint8_t n)
{
    if (mx && mx->fuse.cal_set) fmt_cal(b, n, mx->fuse.cal_mv);
    else snprintf(b, n, "not set");
}
static bool ska_fuse_cal(void) { return mx && mx->fuse.cal_set; }
static void skp_fuse_cal(void)
{
    meter_ext_t *e = meter_ext();
    char t[40], v[16];
    if (!e) { scope_show_popup("Cal leads: no memory"); return; }
    if (meter_submode != 0) { scope_show_popup("Cal leads: needs DC V"); return; }
    fuse_input_refresh(&e->fuse);
    switch (fuse_input_calibrate(&e->fuse)) {
    case FUSE_CAL_OK:
        fmt_cal(v, sizeof v, e->fuse.cal_mv);
        snprintf(t, sizeof t, "Leads cal: %s", v);
        break;
    case FUSE_CAL_TOO_LARGE:
        snprintf(t, sizeof t, "Too large: tips together?");
        break;
    default:
        snprintf(t, sizeof t, "Hold the tips together");
        break;
    }
    scope_show_popup(t);
}

static void skv_cont(char *b, uint8_t n)
{
    if (meter_continuity_fast()) snprintf(b, n, "Fast");
    else snprintf(b, n, "< %d Ohm", (int)meter_continuity_threshold());
}
static void skp_cont(void)
{
    char t[24];
    cont_threshold_idx = (uint8_t)((cont_threshold_idx + 1) % (CONT_THRESHOLD_N + 1));
    if (meter_continuity_fast()) {
        scope_show_popup("Fast: chip tone only");
        return;
    }
    snprintf(t, sizeof t, "Beep below %d Ohm", (int)meter_continuity_threshold());
    scope_show_popup(t);
}

static void clear_peak(void) { audio_reset_peak(); scope_show_popup("Peak reset"); }
static void peak_label(char *b,uint8_t n) { snprintf(b,n,"Reset"); }
static const softkey_bar_t meter_bar_audio = {{
    { "Function", skv_function, skp_function, NULL },
    { "Options", monitor_span, monitor_edit, NULL },
    { "Peak", peak_label, clear_peak, NULL },
    { "View", skv_view, skp_view, NULL },
}};
static const softkey_bar_t meter_bar_cont = {{
    { "Function", skv_function,  skp_function, NULL },
    { "Reset",    skv_reset,     skp_reset,    NULL },
    { "Beep",     skv_cont,      skp_cont,     NULL },
    { "View",     skv_view,      skp_view,     NULL },
}};
static const softkey_bar_t meter_bar_main = {{
    { "Function", skv_function,  skp_function, NULL },
    { "Reset",    skv_reset,     skp_reset,    NULL },
    { "Relative", skv_rel,       skp_rel,      ska_rel },
    { "View",     skv_view,      skp_view,     NULL },
}};
static const softkey_bar_t meter_bar_limits = {{
    { "Function", skv_function,  skp_function, NULL },
    { "Low",      skv_low,       skp_low,      ska_low },
    { "High",     skv_high,      skp_high,     ska_high },
    { "View",     skv_view,      skp_view,     NULL },
}};
/* Fuse type is also on LEFT/RIGHT; the Types page keeps it on a key. */
static const softkey_bar_t meter_bar_fuse = {{
    { "Cal leads", skv_fuse_cal,    skp_fuse_cal,    ska_fuse_cal },
    { "Rating",    skv_fuse_rating, skp_fuse_rating, ska_arrows },
    { "Show",      skv_fuse_show,   skp_fuse_show,   NULL },
    { "View",      skv_view,        skp_view,        NULL },
}};
static const softkey_bar_t meter_bar_fuse_types = {{
    { "Fuse type", skv_fuse_type,   skp_fuse_type,   NULL },
    { "Rating",    skv_fuse_rating, skp_fuse_rating, ska_arrows },
    { "Show",      skv_fuse_show,   skp_fuse_show,   NULL },
    { "View",      skv_view,        skp_view,        NULL },
}};
static const softkey_bar_t meter_bar_fuse_scan = {{
    { "Cal leads", skv_fuse_cal,    skp_fuse_cal,    ska_fuse_cal },
    { "Draw if >", skv_fuse_thresh, skp_fuse_thresh, ska_arrows },
    { "Show",      skv_fuse_show,   skp_fuse_show,   NULL },
    { "View",      skv_view,        skp_view,        NULL },
}};

const softkey_bar_t *meter_softkey_bar(uint8_t layout, uint8_t submode)
{
    if (layout == METER_LAYOUT_AUDIO) return &meter_bar_audio;
    if (layout == METER_LAYOUT_LIMITS) return &meter_bar_limits;
    if (layout == METER_LAYOUT_FUSE)
        return fuse_view == FUSE_VIEW_SCAN  ? &meter_bar_fuse_scan
             : fuse_view == FUSE_VIEW_TYPES ? &meter_bar_fuse_types : &meter_bar_fuse;
    if (submode == 7)                  return &meter_bar_cont;   /* continuity: Beep threshold */
    return &meter_bar_main;
}

static const softkey_bar_t *meter_bar(void)
{
    return meter_softkey_bar(meter_layout, meter_submode);
}

bool meter_softkey_press(int8_t slot)
{
    if (meter_autoselect_is_running()) meter_autoselect_cancel();
    return softkey_bar_press(meter_bar(), slot);
}

void meter_softkeys_draw(void)
{
    uint8_t choice = picker_choice;
#ifdef CH1_STREAM
    if (guard_active()) {
        const theme_t *t=theme_get();
        lcd_fill_rect(0,SOFTKEY_BAR_Y,LCD_WIDTH,SOFTKEY_BAR_H,t->status_bar_bg);
        font_draw_string_center(160,SOFTKEY_BAR_Y+6,"MENU cancel    AUTO voltage",t->text_primary,t->status_bar_bg,&font_small);
        return;
    }
#endif
    if (choice) draw_picker_help(choice & PICK_VIEW);
    else softkey_bar_draw(meter_bar());
}

uint32_t meter_softkeys_epoch(void)
{
    uint8_t choice = picker_choice;
#ifdef CH1_STREAM
    if (guard_active()) return 0x7f000000u|guard_view().phase;
#endif
    return choice ? (choice & PICK_VIEW) : softkey_bar_epoch(meter_bar());
}

/* ═══════════════════════════════════════════════════════════════════
 * Main meter screen draw — dispatches by layout
 * ═══════════════════════════════════════════════════════════════════ */

/* Toggle relative mode — captures current reading as reference */
void meter_toggle_relative(void)
{
    if (!meter_rel_enabled) {
        /* Enable: capture current reading as reference */
        uint8_t mode = meter_submode;
        meter_reading_t reading;
        if (mode >= METER_SUBMODE_COUNT) mode = 0;
        if (meter_data_snapshot(&reading) &&
            live_reading_for_mode(&reading, mode)) {
#ifdef DISPLAY_PIPELINE
            filtered_reading(&reading);
            if (!str_is_number(reading.display_str)) return;
#endif
            format_resistance(&reading);
            meter_rel_reference = reading.value;
        } else {
            meter_rel_reference = 0.0f;
        }
        meter_rel_enabled = true;
    } else {
        meter_rel_enabled = false;
        meter_rel_reference = 0.0f;
    }
}

/* Toggle auto-hold mode */
void meter_toggle_hold(void)
{
    meter_hold_enabled = !meter_hold_enabled;
    if (!meter_hold_enabled) {
        meter_hold_locked = false;
        hold_stable_count = 0;
    } else {
        meter_hold_locked = false;
        hold_stable_count = 0;
        hold_prev_value = 0.0f;
    }
}

#ifdef CH1_STREAM
void guard_draw(void)
{
    guard_t g=guard_view();
    const theme_t *t=theme_get();
    static const char *const phase[]={"","Checking DC","Checking AC","Confirm setup",
        "Blocked","Blocked - OK to retry","Switching","Returning to DC","Meter unavailable"};
    static const char *const cause[]={"","Voltage too high","Overload","Invalid reading",
        "Stale reading","Missing report","Check timed out","Cancelled","Awaiting validation","Setup failed","Checks on","Checks off"};
    const char *msg=cause[g.reason],*hint="";
    if (g.phase==GI_CONFIRM) {
        msg=g.target==9 ? "Power off and discharge" :
            (g.target==2 || g.target==4) ? "mA jack - series only" : "10 A jack - series only";
        hint=g.target==9 ? "OK confirms discharged" : "Disconnect first. OK confirms";
    } else if (g.phase==GI_RETRY) msg="Retry checks before entry";
    else if (g.phase==GI_BLOCK) hint=g.reason==GR_UNTESTED ? "Test build - entry disabled" : "Disconnect power";
    char value[28]="---";
    uint32_t age=xTaskGetTickCount()*portTICK_PERIOD_MS-g.last;
    if (g.valid && age<=GI_SAMPLE_MS) {
        unsigned v=(unsigned)(g.uv<0 ? -(int64_t)g.uv : g.uv);
        snprintf(value,sizeof value,"%s%u.%03u V %s",g.uv<0?"-":"",v/1000000,
                 (v/1000)%1000,g.measured?"AC":"DC");
    }
    static uint32_t epoch;
    static char last[28];
    static uint32_t last_age;
    if (epoch!=g.epoch || meter_screen_retained_valid || picker_drawn) {
        epoch=g.epoch;
        meter_screen_invalidate();
        lcd_fill_rect(0,METER_TOP,LCD_WIDTH,METER_BOTTOM-METER_TOP,t->background);
        font_draw_string_center(160,25,meter_submode_name(g.target),t->text_primary,t->background,&font_medium);
        font_draw_string_center(160,54,phase[g.phase],t->highlight,t->background,&font_medium);
        font_draw_string_center(160,148,msg,t->highlight,t->background,&font_medium);
        font_draw_string_center(160,178,hint,t->text_secondary,t->background,&font_small);
        last[0]=0;
    }
    unsigned bucket=g.valid && age<=GI_SAMPLE_MS ? age/100 : GI_NONE;
    if (bucket!=last_age || !last[0]) {
        last_age=bucket;
        char age_text[26]="";
        if (bucket!=GI_NONE) snprintf(age_text,sizeof age_text,"%u ms old",(unsigned)age);
        lcd_fill_rect(0,128,LCD_WIDTH,18,t->background);
        font_draw_string_center(160,128,age_text,t->text_secondary,t->background,&font_small);
    }
    if (strcmp(value,last)) {
        strcpy(last,value);
        lcd_fill_rect(0,87,LCD_WIDTH,41,t->background);
        font_draw_string_center(160,95,value,t->text_primary,t->background,&font_large);
    }
}
#endif

void draw_meter_screen(void)
{
#ifdef CH1_STREAM
    if (guard_active()) {guard_draw();return;}
#endif
    uint32_t draw_start_cycles = meter_draw_cycles_now();
    const theme_t *th = theme_get();
    uint8_t choice = picker_choice;
    if (choice) {
        draw_meter_picker(choice, th);
        return;
    }
    picker_drawn = 0;
    /* The higher priority input task can switch views mid-draw. Use the
     * same layout for cache invalidation, painting and recording ownership. */
    const uint8_t layout = meter_layout;
    uint8_t mode = meter_submode;
    if (mode >= METER_SUBMODE_COUNT) mode = 0;

    const meter_mode_info_t *m = &meter_modes[mode];
    meter_reading_t reading;

    /* Keepalive traffic is handled by fpga_meter_poll_task at ~4 Hz.
     * Previously, this function called fpga_send_cmd(0x00, 0x09) on every
     * redraw to keep FPGA data frames flowing, which coupled the data
     * acquisition cadence to the UI refresh loop — stop redrawing and the
     * FPGA went silent within ~5 frames. The dedicated poll task decouples
     * the two. See fpga.c:fpga_meter_poll_task and
     * analysis_v120/usart2_isr_state_machine.md. */

    /* Use real FPGA meter data only when it belongs to the currently
     * displayed submode. Never relabel stale voltage data as current,
     * resistance, capacitance, etc. */
    float current_val;
    const char *value_str;
#ifndef DISPLAY_PIPELINE
    static uint32_t last_sample;
#endif

    meter_screen_draw_count++;

    if (!meter_data_snapshot(&reading)) {
        memset(&reading, 0, sizeof(reading));
        reading.display_str[0] = '-';
        reading.display_str[1] = '-';
        reading.display_str[2] = '-';
        reading.display_str[3] = '\0';
        reading.unit_suffix = "";
    }
    /* A repaint, popup dismissal or view change can present the same
     * meter frame again. Only advance history for a new observation. */
#ifdef DISPLAY_PIPELINE
    if (layout == METER_LAYOUT_AUDIO || layout == METER_LAYOUT_BIG || layout == METER_LAYOUT_STATS || layout == METER_LAYOUT_CHART)
        filtered_reading(&reading);
#else
    bool new_sample = !meter_stats_valid || last_sample != reading.update_count ||
                      meter_screen_last_reading_display_update != reading.display_update_count;
#endif
    meter_screen_last_reading_display_update = reading.display_update_count;

    const char *decoded_unit = reading.unit_suffix;
    format_resistance(&reading);
    bool has_live_reading = live_reading_for_mode(&reading, mode);
    meter_screen_last_live = has_live_reading ? 1U : 0U;
    if (has_live_reading) {
        current_val = reading.value;
        value_str = reading.display_str;
    } else {
        current_val = 0.0f;
        value_str = "---";
    }

#ifndef DISPLAY_PIPELINE
    /* Builds without the history consumer (including the web simulator)
     * still feed one observation per new decoded meter report. */
    audio_context(true,mode,layout==METER_LAYOUT_AUDIO,meter_hold_is_on(),xTaskGetTickCount());
    if (has_live_reading && new_sample && reading.unit_suffix) {
        if (reading.result_class==METER_RESULT_NORMAL && str_is_number(value_str)) {
            float scale=meter_unit_scale(reading.unit_suffix);
            float count=scale;
            for (int i=str_decimals(value_str);i>0;i--) count*=.1f;
            audio_report(mode,current_val*scale,current_val*scale,count,xTaskGetTickCount());
        } else audio_invalid(mode,reading.result_class==METER_RESULT_OVERLOAD);
    }
    if (mode == 6 && has_live_reading && reading.result_class == METER_RESULT_NORMAL)
        history_units(reading.unit_suffix, str_decimals(value_str));
#endif

    /* Apply relative offset if enabled */
    float display_val = current_val;
    if (meter_rel_enabled) {
        display_val = current_val - meter_rel_reference;
    }

    /* If auto-hold is locked, use the held value */
    if (meter_hold_enabled && meter_hold_locked) {
        display_val = meter_hold_value;
        if (meter_rel_enabled) {
            display_val = meter_hold_value - displayed_reference(mode, mx ? mx->held_unit : NULL);
        }
    }

#ifndef DISPLAY_PIPELINE
    if (has_live_reading && new_sample) {
        last_sample = reading.update_count;
        if (mode != 6 || reading.result_class == METER_RESULT_NORMAL)
            meter_update_stats(current_val);
    }
#endif

    /* Continuity visual indicator: flash the entire background green
     * when continuity is detected (resistance < 50 ohms).
     * This helps in noisy environments where the buzzer can't be heard. */
    bool continuity_flash = false;
    if (mode == 7) {
        /* Flash green for parser-confirmed continuity/zero-short frames. */
        continuity_flash = meter_continuity_short_active(&reading,
                                                         has_live_reading,
                                                         current_val);
    }
    uint8_t continuity_flash_u = continuity_flash ? 1U : 0U;

    bool history = layout == METER_LAYOUT_CHART || layout == METER_LAYOUT_STATS;
    /* Allocate only on first use. A failed allocation still allows a
     * complete render, and no display memory is shared with CAN or FFT. */
    if (history && !picture) picture = pvPortMalloc(sizeof *picture);
    bool full_clear =
        (history && !picture) ||
        !meter_screen_retained_valid ||
        meter_screen_last_mode != mode ||
        meter_screen_last_layout != layout ||
        meter_screen_last_theme != theme_get_id() ||
        meter_screen_last_rel_enabled != meter_rel_enabled ||
        meter_screen_last_hold_enabled != meter_hold_enabled ||
        meter_screen_last_hold_locked != meter_hold_locked ||
        meter_screen_last_continuity_flash != continuity_flash_u ||
        meter_screen_last_debug_overlay != meter_debug_overlay;

    uint16_t clear_bg = continuity_flash ? th->success : th->background;
    if (full_clear) {
        lcd_fill_rect(0, METER_TOP, LCD_WIDTH, METER_BOTTOM - METER_TOP, clear_bg);
        meter_screen_full_clear_count++;
    }

    meter_screen_retained_valid = true;
    meter_screen_last_mode = mode;
    meter_screen_last_layout = layout;
    meter_screen_last_theme = theme_get_id();
    meter_screen_last_rel_enabled = meter_rel_enabled;
    meter_screen_last_hold_enabled = meter_hold_enabled;
    meter_screen_last_hold_locked = meter_hold_locked;
    meter_screen_last_continuity_flash = continuity_flash_u;
    meter_screen_last_debug_overlay = meter_debug_overlay;

    uint16_t ind_x = 4;
    /* REL indicator (Graph/Stats; Big and Limits draw their own badge row) */
    if (meter_rel_enabled && history && full_clear) {
        lcd_fill_rect(ind_x, METER_TOP + 1, 28, 13, th->highlight);
        font_draw_string(ind_x + 2, METER_TOP + 2, "REL",
                         th->background, th->highlight, &font_small);
        ind_x += 32;
    }

    /* HOLD indicator */
    if (meter_hold_enabled && history && full_clear) {
        uint16_t hold_bg = meter_hold_locked ? th->warning : th->grid_center;
        lcd_fill_rect(ind_x, METER_TOP + 1, 36, 13, hold_bg);
        font_draw_string(ind_x + 2, METER_TOP + 2,
                         meter_hold_locked ? "HOLD" : "hold",
                         th->background, hold_bg, &font_small);
        ind_x += 40;
    }

    /* HOLD shows the text that was on screen at the press; REL re-prints the
     * difference with the reading's own decimals (it used 2, F42). */
    if (meter_hold_is_on() && mx && mx->held[0] && !meter_rel_enabled) {
        value_str = mx->held;
    } else if ((meter_rel_enabled && has_live_reading && str_is_number(value_str)) ||
               meter_hold_is_on()) {
        static char adjusted_str[16];
        int decimals = str_decimals(meter_hold_is_on() && mx && mx->held[0]
                                    ? mx->held : reading.display_str);
        fmt_float(adjusted_str, sizeof(adjusted_str), display_val, decimals);
        value_str = adjusted_str;
    }

    bool repaint = full_clear || meter_debug_overlay;
    if (history) compact_reading(m, mode, &reading, value_str, repaint);
    switch (layout) {
    case METER_LAYOUT_CHART:
        meter_field(FIELD_RANGE, 16, METER_TOP + 40, false, live_range_label(m, &reading, mode),
                    th->text_secondary, &font_small, repaint);
        draw_meter_chart(current_val, repaint);
        break;
    case METER_LAYOUT_STATS:
        draw_meter_stats(m, repaint);
        break;
    case METER_LAYOUT_FUSE: {
        /* The drop across the fuse, in mV, from a DC-volts reading (held
         * while HOLD is on). Anything else is "no reading", never a guess.
         * Live readings are judged on the meter's last frames; the lead
         * cal comes off both. A held reading was steady enough to hold. */
        float mv = 0.0f;
        int8_t dec = (mode == 0) ? -1 : -2;            /* -2: on another function */
        bool steady = true;
        meter_ext_t *e = meter_ext();
        if (mode == 0) {
            if (meter_hold_is_on() && mx && mx->held[0]) {
                if (fuse_drop_mv_from_reading(meter_hold_value, mx->held_unit, &mv))
                    dec = (int8_t)fuse_mv_decimals(mx->held, mx->held_unit);
            } else if (has_live_reading &&
                       fuse_drop_mv_from_reading(reading.value, reading.unit_suffix, &mv)) {
                dec = (int8_t)fuse_mv_decimals(reading.display_str, reading.unit_suffix);
                if (e) {
                    fuse_input_refresh(&e->fuse);
                    steady = fuse_input_steady(&e->fuse);
                }
            }
        }
        if (dec < 0 && e) fuse_input_clear(&e->fuse);
        if (dec >= 0 && e && e->fuse.cal_set) mv -= e->fuse.cal_mv;
        draw_fuse_screen(mv, dec, steady, full_clear);
        break;
    }
    case METER_LAYOUT_AUDIO:
        monitor_draw(mode,value_str,display_unit(m,&reading,mode),repaint);
        break;
    case METER_LAYOUT_LIMITS:
        draw_meter_limits(m, mode, &reading, has_live_reading, value_str);
        break;
    default:
        draw_meter_big(m, mode, &reading, has_live_reading, value_str, clear_bg,
                       full_clear || meter_debug_overlay);
        break;
    }

    /* ── DEBUG OVERLAY — FPGA meter frame capture ──
     *
     * Used during reverse engineering to correlate the 12-byte RX
     * frame + parsed BCD + f6 history with known-input readings.
     * This is how we found the upper-nibble band-interpretation bug
     * (frame[6] = 0x0A/0x0B/0x0D/... all meant low-Ω).
     *
     * Disabled by default in release builds — the block is still
     * compiled in so it can be re-enabled from the debugger or a
     * future settings toggle without a rebuild. To enable, set
     * meter_debug_overlay = true via a breakpoint, a settings entry,
     * or a button handler.
     */
    if (meter_debug_overlay) {
        char dbg[64];
        const char *hex = "0123456789ABCDEF";
        uint16_t dy = LCD_HEIGHT - 48;
        uint16_t dbg_bg = 0x0000;  /* black */
        lcd_fill_rect(0, dy, LCD_WIDTH, 30, dbg_bg);

        int i = 0;

        /* Short frame counter prefix so we can see updates */
        dbg[i++] = 'F';
        { uint16_t fc = fpga.frame_count; char tmp[6]; int t = 0;
          if (fc == 0) tmp[t++] = '0';
          else while (fc > 0 && t < 5) { tmp[t++] = '0' + (fc % 10); fc /= 10; }
          for (int j = t - 1; j >= 0; j--) dbg[i++] = tmp[j]; }
        dbg[i++] = ' ';

        /* All 12 frame bytes — fits in 64-char buffer with room to spare.
         * 12 bytes × 3 chars ("HH ") = 36 chars, plus ~8 prefix = ~44 total. */
        for (int b = 0; b < 12; b++) {
            uint8_t v = fpga.rx_frame[b];
            dbg[i++] = hex[(v >> 4) & 0xF];
            dbg[i++] = hex[v & 0xF];
            if (b < 11) dbg[i++] = ' ';
        }
        dbg[i] = '\0';

        font_draw_string(4, dy + 2, dbg, 0x07E0, dbg_bg, &font_small);

        /* Second debug line: nibble pairs → digits, probe_type, bcd_value */
        {
            const char *hex = "0123456789ABCDEF";
            int j = 0;
            char db2[48];

            /* Nibble pairs (pre-lookup) */
            db2[j++] = 'N';
            for (int k = 0; k < 4; k++) {
                uint8_t n = reading.dbg_nibbles[k];
                db2[j++] = hex[(n >> 4) & 0xF];
                db2[j++] = hex[n & 0xF];
                db2[j++] = ' ';
            }

            /* Decoded digits (post-lookup) */
            db2[j++] = 'D';
            for (int k = 0; k < 4; k++) {
                uint8_t d = reading.dbg_raw_digits[k];
                db2[j++] = hex[(d >> 4) & 0xF];
                db2[j++] = hex[d & 0xF];
                db2[j++] = ' ';
            }

            /* Probe type and range */
            db2[j++] = 'P';
            db2[j++] = '0' + reading.probe_type;
            db2[j++] = ' ';
            db2[j++] = 'R';
            db2[j++] = '0' + reading.range_indicator;
            db2[j++] = ' ';

            /* Raw BCD */
            db2[j++] = '=';
            { int bcd = reading.bcd_value; char tmp[6]; int t = 0;
              if (bcd == 0) tmp[t++] = '0';
              else { int v = bcd; while (v > 0 && t < 5) { tmp[t++] = '0' + (v % 10); v /= 10; } }
              for (int q = t - 1; q >= 0; q--) db2[j++] = tmp[q]; }

            /* Decoder state — what dp and unit the parser chose for
             * the most recent frame. If this says "dp1 kOhm" but the
             * main reading still shows "32.30", we know the UI path
             * is ignoring it. If this says "dp2 Ohm", the decoder
             * didn't fire at all. */
            db2[j++] = ' ';
            db2[j++] = 'd';
            db2[j++] = 'p';
            db2[j++] = '0' + (reading.decimal_pos & 7);
            db2[j++] = ' ';
            const char *us = decoded_unit;
            if (us != NULL) {
                while (*us && j < (int)sizeof(db2) - 1) db2[j++] = *us++;
            }

            db2[j] = '\0';
            font_draw_string(4, dy + 16, db2, 0xFFE0, dbg_bg, &font_small);
        }

        /* Third line: distinct frame[6] values seen since boot.
         * Reveals how many different frame types the FPGA is sending
         * per measurement — without this we can't distinguish real
         * range frames from coincidentally-matching spurious frames. */
        {
            const char *hex2 = "0123456789ABCDEF";
            char db3[64];
            int k = 0;
            db3[k++] = 'f';
            db3[k++] = '6';
            db3[k++] = ':';
            db3[k++] = ' ';
            for (int idx = 0; idx < meter_f6_history_count &&
                              k < (int)sizeof(db3) - 4; idx++) {
                uint8_t v = meter_f6_history[idx];
                db3[k++] = hex2[(v >> 4) & 0xF];
                db3[k++] = hex2[v & 0xF];
                db3[k++] = ' ';
            }
            db3[k] = '\0';
            /* Render in cyan, below the yellow line. */
            font_draw_string(4, dy + 30, db3, 0x07FF, dbg_bg, &font_small);
        }
    }

    meter_record_draw_time(draw_start_cycles, full_clear);
#ifdef DISPLAY_PIPELINE
    static uint32_t painted;
    if (has_live_reading && filtered_seq == reading.update_count && painted != filtered_seq &&
        smoothing.valid && !meter_hold_is_on()) {
        painted = filtered_seq;
        uint32_t ms = xTaskGetTickCount() - smoothing.tick;
        measure_stats.age_ms = ms;
        if (ms > measure_stats.worst_ms) measure_stats.worst_ms = ms;
        ++measure_stats.painted;
        ++measure_stats.latency[ms<=17 ? 0 : ms<=34 ? 1 : ms<=50 ? 2 :
                                ms<=100 ? 3 : ms<=200 ? 4 : 5];
    }
#endif
}
