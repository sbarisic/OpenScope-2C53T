#include <stdlib.h>
/*
 * OpenScope 2C53T - Oscilloscope UI
 *
 * Waveform display with:
 *   - Trigger level arrow + dotted line
 *   - Ground reference markers (CH1/CH2 zero-volt arrows)
 *   - Trigger status badge (Auto/Trig'd/Ready/Stop)
 *   - Run/Stop indicator
 *   - Auto-measurement badges (Freq, Vpp, Vrms, Duty, Period, Rise)
 *   - Quick-change popup overlay
 */

#include "ui.h"
#include "lcd.h"
#include "font.h"
#include "font_blend.h"
#include "theme.h"
#include "scope_state.h"
#include "scope_geom.h"
#include "scope_layout.h"
#include "scope_strip.h"
#include "softkey.h"
#include "avg_sample.h"
#include "scope_measure.h"
#include "scope_cal.h"
#include "scope_timebase.h"
#include "scope_cursor.h"
#include "scope_freq.h"
#include "scope_record.h"
#include "math_channel.h"
#include "persistence.h"
#include "fpga.h"
#include "FreeRTOS.h"   /* pvPortMalloc — the X-Y snapshot buffers */
#include "task.h"       /* xTaskGetTickCount — the out-of-scope popup overlay */
#include "scope_trigger.h"
#include "trig_edge.h"
#include "trig_pos.h"
#include "scope_mask.h"
#ifdef FEATURE_FFT
#include "fft_live.h"
#include "fft_test_signals.h"
#endif
#include "at32f403a_407.h"  /* GPIO port reads in the debug overlay */
#include <stdio.h>
#include <math.h>
#include "drawstat.h"
#include <string.h>

/* ═══════════════════════════════════════════════════════════════════
 * Layout constants
 * ═══════════════════════════════════════════════════════════════════ */

#ifdef DISPLAY_PIPELINE
#include "presenter.h"
#include "ch1_pair.h"
_Static_assert(FPGA_ADC_BUF_SIZE==CH1_PAIR_LANE,"ADC record size");
#include "shared_mem.h"

/* The display owns this copy. fpga.c changes both arrays, format flags
 * and trigger position in a single odd/even generation transaction.
 * Never block SPI for an LCD transfer, including when a mask stops it. */
static struct {
    uint8_t sample[2][FPGA_ADC_BUF_SIZE];
    union {
        int8_t frac[2][FPGA_ADC_BUF_SIZE];
        uint8_t combined[CH1_PAIR_SIZE];
    };
    uint32_t id, observed, ticks[8];
    uint8_t rate;
    int32_t anchor,q4;
    uint8_t source;
    bool averaged,peak,ordered,anchored,waterfall,paired;
} screen;

#ifdef AWG
#include "probe_tool.h"
_Static_assert(PROBE_POINTS==FPGA_ADC_BUF_SIZE,"probe window");
const uint8_t *probe_trace(unsigned channel,uint32_t since,uint32_t now)
{
    if (!screen.id || screen.rate!=PROBE_RATE || screen.averaged || screen.peak ||
        screen.paired || screen.waterfall || (int32_t)(screen.ticks[0]-since)<0 ||
        now-screen.ticks[0]>300) return NULL;
    return screen.sample[channel];
}
#endif
uint32_t display_capture_id(void) { return screen.id; }
/* A stopped or waiting trace retains the period of the published frame. */
uint8_t display_timebase(void)
{
    return screen.id ? screen.rate : scope_state_get()->timebase_idx;
}
bool display_snapshot(void)
{
    if (!fpga_data_ready()) { screen.id=0; display_invalidate(); return true; }
    uint32_t start=DWT->CYCCNT;
    for (unsigned attempt=0;attempt<2 && fpga_has_staging();++attempt) {
        screen.observed=xTaskGetTickCount();
        uint32_t gen=fpga_acq_frame_generation();
        if (!gen || (gen&1u)) continue;
        if (screen.id==gen) return true;
        screen.id=0;
        __DMB();
        for (unsigned j=0;j<8;j++) screen.ticks[j]=fpga_acq_frame_tick(gen-2*j);
        screen.rate=fpga_acq_frame_rate();
#ifdef FPGA_WATERFALL
        screen.waterfall=fpga_acq_waterfall();
        screen.paired=fpga_acq_paired();
#endif
        screen.source=fpga_acq_trig_source_get();
        screen.q4=fpga_acq_trig_q4_get();
        screen.ordered=fpga_acq_record_time_ordered();
        screen.peak=fpga_acq_record_peak();
        for (unsigned ch=0;ch<2;ch++) {
            const volatile uint8_t *src=ch?fpga_get_ch2_buf():fpga_get_ch1_buf();
            if (!src) return false;
            const volatile int8_t *fr=fpga_acq_frac(src);
            memcpy(screen.sample[ch],(const void *)src,FPGA_ADC_BUF_SIZE);
            screen.averaged=fr!=NULL;
            if (fr) memcpy(screen.frac[ch],(const void *)fr,FPGA_ADC_BUF_SIZE);
        }
        screen.anchored=!screen.waterfall && screen.ordered && fpga_acq_trig_index(screen.sample[screen.source&1],
            scope_state_get()->trigger.edge==TRIG_RISING,&screen.anchor);
        __DMB();
        if (gen==fpga_acq_frame_generation() && fpga_data_ready()) {
#ifdef FPGA_WATERFALL
            if (screen.paired) {
                ch1_pair_build(screen.combined,screen.sample[0],screen.sample[1]);
                ++display_stats.paired_frames;
            }
#endif
            screen.id=gen;
            display_stats.snapshot_cycles=DWT->CYCCNT-start;
            return true;
        }
        ++display_stats.retries;
    }
    ++display_stats.expired;
    return false;
}

static const volatile int8_t *screen_frac(const volatile uint8_t *p)
{
    uintptr_t offset=(uintptr_t)p-(uintptr_t)screen.sample;
    if (offset>=sizeof screen.sample) return fpga_acq_frac(p);
    return screen.averaged ? (const int8_t *)screen.frac+offset : NULL;
}
static bool screen_anchor(const volatile uint8_t *buf,bool rising,int32_t *idx)
{
    if ((uintptr_t)buf-(uintptr_t)screen.sample>=sizeof screen.sample)
        return fpga_acq_trig_index(buf,rising,idx);
    *idx=screen.anchor;
    return screen.anchored;
}
#endif

#ifdef DISPLAY_PIPELINE
#define view_ch1() (screen.sample[0])
#define view_ch2() (screen.sample[1])
#define view_gen() (screen.id)
#define view_frac screen_frac
#define view_ready() (screen.id!=0)
#define view_peak() (screen.peak)
#define view_q4() (screen.id ? screen.q4 : fpga_acq_trig_q4_get())
#define view_anchor screen_anchor
#else
#define view_ch1 fpga_get_ch1_buf
#define view_ch2 fpga_get_ch2_buf
#define view_gen fpga_acq_frame_generation
#define view_frac fpga_acq_frac
#define view_ready fpga_data_ready
#define view_peak fpga_acq_record_peak
#define view_q4 fpga_acq_trig_q4_get
#define view_anchor fpga_acq_trig_index
#endif

#define SCOPE_TOP       SCOPE_PLOT_TOP     /* below the status bar (scope_geom.h) */
#define SCOPE_BOT       SCOPE_PLOT_BOT     /* above the measurement strip */
#define SCOPE_H         SCOPE_PLOT_H       /* 168 or 216 px = 8 x 21 or 27 px */
#define SCOPE_MID_Y     (SCOPE_TOP + SCOPE_H / 2)
#ifdef SCOPE_DEBUG_OVERLAY
#define SCOPE_DBG_Y     (SCOPE_BOT - 44)   /* top of the debug strip */
#endif

/* The live band (the compositor's per-column repaint) ends at the plot's
 * bottom edge: since slice 2 of the softkey UI (2026-12-16) the measurements
 * live in a strip BELOW the plot (scope_strip.h), so nothing fixed sits
 * inside the band any more. Debug builds stop it above their debug lines. */
#ifdef SCOPE_DEBUG_OVERLAY
#define LIVE_BAND_BOT   SCOPE_DBG_Y
#else
#define LIVE_BAND_BOT   SCOPE_VIS_BOT      /* above the bar when it covers the plot */
#endif

/*
 * How many consecutive refusals the Freq badge holds its last reading for.
 * At the measured ~46% refusal rate a hold of 8 frames makes a dropout
 * visible only when the signal genuinely goes away, while still expiring
 * fast enough that a removed probe blanks the badge within a second.
 */
#define FREQ_HOLD_FRAMES  8u

/* Quick-change popup */
#define POPUP_W         200
#define POPUP_H         36
#define POPUP_X         ((LCD_WIDTH - POPUP_W) / 2)
#define POPUP_Y         ((LCD_HEIGHT - POPUP_H) / 2)

/* ═══════════════════════════════════════════════════════════════════
 * Quick-change popup state (shared with main.c via extern)
 * ═══════════════════════════════════════════════════════════════════ */

static char popup_text[32] = "";
#ifdef DISPLAY_PIPELINE
static uint32_t popup_until;
#define AGE_POPUP() do { if ((int32_t)(xTaskGetTickCount()-popup_until)>=0) popup_frames=0; } while (0)
#else
#define AGE_POPUP() (--popup_frames)
#endif
static uint8_t popup_frames = 0;  /* Countdown: show for N frames then dismiss */

/* Has the box been painted for THIS popup? The incremental path paints it
 * once and then leaves it alone (see draw_scope_live_frame's hole); the full
 * path repaints it every frame anyway. Without this, every live frame would
 * repaint the box and the text would strobe at the capture rate. */
static bool popup_painted = false;

#define POPUP_DURATION 10  /* ~500ms at 20fps */

/* Popups outside the scope (2026-10-06, softkey UI P0; findings F15, F20).
 * The scope's popup is counted in scope frames, and only the scope renderer
 * counted them -- so a popup raised in the meter, siggen or settings never
 * appeared there, and turned up stale on the next scope visit. Outside the
 * scope it is now a tick-timed overlay the display task services, sized to
 * its text instead of a fixed 200 px box. */
#define POPUP_OVERLAY_MS 1200u
static bool     ov_pending;
static bool     ov_drawn;
static uint32_t ov_until;

void scope_show_popup(const char *text)
{
    int i = 0;
    while (text[i] && i < (int)sizeof(popup_text) - 1) {
        popup_text[i] = text[i];
        i++;
    }
    popup_text[i] = '\0';
    if (current_mode == MODE_OSCILLOSCOPE) {
        popup_frames = POPUP_DURATION;
#ifdef DISPLAY_PIPELINE
        popup_until=xTaskGetTickCount()+pdMS_TO_TICKS(50*POPUP_DURATION);
#endif
        popup_painted = false;
    } else {
        popup_frames = 0;
        ov_pending = true;
        ov_drawn = false;
        ov_until = xTaskGetTickCount() + pdMS_TO_TICKS(POPUP_OVERLAY_MS);
    }
}

static void draw_overlay_box(void)
{
    const theme_t *th = theme_get();
    const font_t *f = &font_large;
    uint16_t tw = font_string_width(popup_text, f);
    if (tw > LCD_WIDTH - 28) { f = &font_medium; tw = font_string_width(popup_text, f); }
    uint16_t w = tw + 24;
    if (w > LCD_WIDTH - 4) w = LCD_WIDTH - 4;
    uint16_t h = (uint16_t)(f->height + 12);
    uint16_t x = (uint16_t)((LCD_WIDTH - w) / 2);
    uint16_t y = (uint16_t)((LCD_HEIGHT - h) / 2);
    lcd_fill_rect(x, y, w, 1, th->highlight);
    lcd_fill_rect(x, y + h - 1, w, 1, th->highlight);
    lcd_fill_rect(x, y + 1, 1, h - 2, th->highlight);
    lcd_fill_rect(x + w - 1, y + 1, 1, h - 2, th->highlight);
    lcd_fill_rect(x + 1, y + 1, w - 2, 5, th->background);
    font_draw_string_box(x + 1, y + 6, w - 2, popup_text, th->text_primary,
                         th->background, f, FONT_ALIGN_CENTER);
    lcd_fill_rect(x + 1, y + 6 + f->height, w - 2, (uint16_t)(h - 7 - f->height), th->background);
}

int ui_popup_overlay_service(bool screen_repainted)
{
    if (!ov_pending) return 0;
    if ((int32_t)(xTaskGetTickCount() - ov_until) >= 0) {
        ov_pending = false;
        ov_drawn = false;
        return 2;                       /* expired: caller repaints the screen */
    }
    if (!ov_drawn || screen_repainted) {
        draw_overlay_box();
        ov_drawn = true;
        return 1;
    }
    return 0;
}

void ui_popup_overlay_cancel(void)
{
    ov_pending = false;
    ov_drawn = false;
}

bool scope_popup_active(void)
{
    return popup_frames > 0;
}

/* ═══════════════════════════════════════════════════════════════════
 * Grid
 * ═══════════════════════════════════════════════════════════════════ */

void draw_scope_grid(void)
{
    const theme_t *th = theme_get();
    uint16_t x, y;

    /* Vertical grid lines (dotted) */
    for (x = 0; x < LCD_WIDTH; x += 32) {
        for (y = SCOPE_TOP; y < SCOPE_BOT; y += 2)
            lcd_set_pixel(x, y, th->grid);
    }
    /* Horizontal grid lines (dotted) */
    for (y = SCOPE_TOP; y < SCOPE_BOT; y += SCOPE_GRID_PX) {
        for (x = 0; x < LCD_WIDTH; x += 2)
            lcd_set_pixel(x, y, th->grid);
    }

    /* Center crosshair (solid) */
    for (x = 0; x < LCD_WIDTH; x++)
        lcd_set_pixel(x, SCOPE_MID_Y, th->grid_center);
    for (y = SCOPE_TOP; y < SCOPE_BOT; y++)
        lcd_set_pixel(LCD_WIDTH / 2, y, th->grid_center);
}

/* ═══════════════════════════════════════════════════════════════════
 * Trigger level indicator
 * ═══════════════════════════════════════════════════════════════════ */

/* trig_y comes from trigger_marker_y_*() below: the row where the HARDWARE
 * fires, not `level` pixels above centre (which is what this drew until
 * 2026-09-22, unrelated to an autofit trace). */
static void draw_trigger_indicator(const scope_state_t *ss, const theme_t *th,
                                   int16_t trig_y)
{
    if (trig_y < SCOPE_TOP + 2) trig_y = SCOPE_TOP + 2;
    if (trig_y > SCOPE_BOT - 3) trig_y = SCOPE_BOT - 3;

    /* Right-edge arrow: small triangle pointing left */
    uint16_t ax = LCD_WIDTH - 1;
    lcd_set_pixel(ax,     (uint16_t)trig_y, th->trigger);
    lcd_set_pixel(ax - 1, (uint16_t)trig_y, th->trigger);
    lcd_set_pixel(ax - 2, (uint16_t)trig_y, th->trigger);
    lcd_set_pixel(ax - 3, (uint16_t)trig_y, th->trigger);
    lcd_set_pixel(ax - 4, (uint16_t)trig_y, th->trigger);
    lcd_set_pixel(ax - 1, (uint16_t)(trig_y - 1), th->trigger);
    lcd_set_pixel(ax - 2, (uint16_t)(trig_y - 2), th->trigger);
    lcd_set_pixel(ax - 1, (uint16_t)(trig_y + 1), th->trigger);
    lcd_set_pixel(ax - 2, (uint16_t)(trig_y + 2), th->trigger);

    /* Dotted horizontal line at trigger level; denser while UP/DOWN are
     * adjusting it, so the user can see which control the arrows own. */
    for (uint16_t x = 0; x < LCD_WIDTH - 6; x += (scope_trig_level_focus ? 2u : 4u))
        lcd_set_pixel(x, (uint16_t)trig_y, th->trigger);

    /* Trigger edge indicator (small arrow next to the trigger arrow) */
    if (ss->trigger.edge == TRIG_RISING) {
        /* Up arrow: rising edge */
        lcd_set_pixel(ax - 6, (uint16_t)(trig_y + 2), th->trigger);
        lcd_set_pixel(ax - 6, (uint16_t)(trig_y + 1), th->trigger);
        lcd_set_pixel(ax - 6, (uint16_t)trig_y,       th->trigger);
        lcd_set_pixel(ax - 6, (uint16_t)(trig_y - 1), th->trigger);
        lcd_set_pixel(ax - 7, (uint16_t)trig_y,       th->trigger);
        lcd_set_pixel(ax - 5, (uint16_t)trig_y,       th->trigger);
    } else {
        /* Down arrow: falling edge */
        lcd_set_pixel(ax - 6, (uint16_t)(trig_y - 2), th->trigger);
        lcd_set_pixel(ax - 6, (uint16_t)(trig_y - 1), th->trigger);
        lcd_set_pixel(ax - 6, (uint16_t)trig_y,       th->trigger);
        lcd_set_pixel(ax - 6, (uint16_t)(trig_y + 1), th->trigger);
        lcd_set_pixel(ax - 7, (uint16_t)trig_y,       th->trigger);
        lcd_set_pixel(ax - 5, (uint16_t)trig_y,       th->trigger);
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Ground reference markers (left edge)
 * ═══════════════════════════════════════════════════════════════════ */

/* Session-only offsets. The channel position fields are also used in
 * FPGA commands. Never change those registers to scroll captured data. */
static volatile int16_t pan_x, pan_y[2], aligned_start;
static volatile uint32_t pan_revision;

bool scope_pan_pending(void)
{
    static uint32_t painted;
    uint32_t latest = pan_revision;
    if (painted == latest) return false;
    painted = latest;
    return true;
}

void scope_pan(int dx, int dy, bool reset)
{
    if (reset) {
        pan_x = pan_y[0] = pan_y[1] = 0;
    } else {
        int base = aligned_start;
        if (dx) {
            int start = pan_start(base, pan_x, FPGA_ADC_BUF_SIZE, LCD_WIDTH);
            pan_x = pan_start(start, dx, FPGA_ADC_BUF_SIZE, LCD_WIDTH) - base;
        }
        unsigned ch = active_channel == 1;
        if (dy) pan_y[ch] = pan_limit(pan_y[ch] + dy, -SCOPE_H, SCOPE_H);
    }
    ++pan_revision;
}

static bool display_source_ch2(const scope_state_t *ss)
{
#ifdef DISPLAY_PIPELINE
    if (screen.id && !ss->running) return screen.source == 1;
#endif
    return ss->trigger.source == TRIG_SRC_CH2;
}

static int16_t ground_shift[2];

static int ground_row(int ch, bool dual)
{
    int top = dual && ch ? SCOPE_MID_Y + 1 : SCOPE_TOP;
    int bot = dual && !ch ? SCOPE_MID_Y - 1 : SCOPE_BOT;
    return pan_limit((top + bot) / 2 + pan_y[ch] + (dual ? ground_shift[ch] : 0),
                     top + 2, bot - 3);
}

static void draw_ground_markers(const scope_state_t *ss, const theme_t *th)
{
    /* CH1 ground marker — small right-pointing arrow with "1" */
    if (ss->ch1.enabled) {
        int16_t ch1_y = ground_row(0, ss->ch1.enabled && ss->ch2.enabled);
        if (ch1_y >= SCOPE_TOP + 2 && ch1_y <= SCOPE_BOT - 3) {
            lcd_set_pixel(0, (uint16_t)ch1_y, th->ch1);
            lcd_set_pixel(1, (uint16_t)ch1_y, th->ch1);
            lcd_set_pixel(2, (uint16_t)ch1_y, th->ch1);
            lcd_set_pixel(3, (uint16_t)ch1_y, th->ch1);
            lcd_set_pixel(1, (uint16_t)(ch1_y - 1), th->ch1);
            lcd_set_pixel(2, (uint16_t)(ch1_y - 2), th->ch1);
            lcd_set_pixel(1, (uint16_t)(ch1_y + 1), th->ch1);
            lcd_set_pixel(2, (uint16_t)(ch1_y + 2), th->ch1);
            font_draw_string(5, (uint16_t)(ch1_y - 5), "1",
                             th->ch1, th->ch1, &font_small);
        }
    }

    /* CH2 ground marker */
    if (ss->ch2.enabled) {
        int16_t ch2_y = ground_row(1, ss->ch1.enabled && ss->ch2.enabled);
        if (ch2_y >= SCOPE_TOP + 2 && ch2_y <= SCOPE_BOT - 3) {
            lcd_set_pixel(0, (uint16_t)ch2_y, th->ch2);
            lcd_set_pixel(1, (uint16_t)ch2_y, th->ch2);
            lcd_set_pixel(2, (uint16_t)ch2_y, th->ch2);
            lcd_set_pixel(3, (uint16_t)ch2_y, th->ch2);
            lcd_set_pixel(1, (uint16_t)(ch2_y - 1), th->ch2);
            lcd_set_pixel(2, (uint16_t)(ch2_y - 2), th->ch2);
            lcd_set_pixel(1, (uint16_t)(ch2_y + 1), th->ch2);
            lcd_set_pixel(2, (uint16_t)(ch2_y + 2), th->ch2);
            font_draw_string(5, (uint16_t)(ch2_y - 5), "2",
                             th->ch2, th->ch2, &font_small);
        }
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Run/Stop indicator
 * ═══════════════════════════════════════════════════════════════════ */

static void draw_run_stop(const scope_state_t *ss, const theme_t *th)
{
    if (!ss->running) {
        /* Prominent STOP badge top-center */
        uint16_t bw = 40;
        uint16_t bx = (LCD_WIDTH - bw) / 2;
        lcd_fill_rect(bx, SCOPE_TOP + 2, bw, 16, th->warning);
        font_draw_string_center(LCD_WIDTH / 2, SCOPE_TOP + 4, "STOP",
                                th->text_primary, th->warning, &font_small);
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Measurement strip (below the plot; scope_strip.c formats and draws it)
 * ═══════════════════════════════════════════════════════════════════ */


/*
 * Measure one channel's live capture record.
 *
 * Returns false — and leaves *m zeroed — unless the FPGA has actually
 * delivered samples. view_ready() is the same gate the waveform plot
 * uses (see draw_demo_waveform), so the badges and the trace can never
 * disagree about whether what is on screen is real.
 */
#ifndef DISPLAY_PIPELINE
static bool measure_live_channel(const volatile uint8_t *buf,
                                 scope_measure_t *m)
{
    memset(m, 0, sizeof(*m));
    if (!view_ready() || buf == NULL)
        return false;

    /* Tear-checked read (audit 2026-08-20, P0.2). fpga.c now stages each
     * capture and commits it in a ~10 µs window bracketed by the frame
     * generation counter (odd = commit in progress); a commit landing inside
     * our analysis pass would splice two frames through every statistic, so
     * reject the result if all three attempts tear. The volatile cast is
     * safe because the generation check is what detects concurrent writes. */
    for (int attempt = 0; attempt < 3; attempt++) {
        uint32_t g0 = view_gen();
        scope_measure_record((const uint8_t *)buf, FPGA_ADC_BUF_SIZE, m);
        scope_measure_refine((const uint8_t *)buf, (const int8_t *)view_frac(buf), FPGA_ADC_BUF_SIZE, m);
        if ((g0 & 1u) == 0u && view_gen() == g0)
            return m->valid;
    }
    return false;
}
#else
#include "scope_timing.inc"
#endif


/*
 * Vertical calibration now lives in scope_cal.c, per CHANNEL as well as per
 * range, because the two channels have different frontends and measure
 * different gains on the same range index.
 *
 * WITHDRAWN 2026-08-18 — what used to be here was a two-case switch:
 *     case 2: 1.0f/347.0f   ("20mV/div")
 *     case 8: 1.0f/154.0f   ("2V/div")
 * The five-amplitude sweep of 2026-08-17 contradicts both. Range 2 rails on
 * both channels and yields no span at all; range 8 measures 279 mV/count, not
 * 6.49. The full provenance and the reason the replacement is tiered rather
 * than a flat table is in scope_cal.h.
 *
 * The compile-time check below is what keeps the volts/div label honest.
 * SCOPE_CAL_COUNTS_PER_DIV is a claim about THIS renderer's geometry — the
 * grid pitch against a plot showing 256 counts (21 px of 168 since the
 * measurement strip, 2026-12-16; 24 of 192 with the softkey bar alone; 26 of
 * 206 before). If either changes, the label silently
 * starts meaning something else, so make that a build failure instead.
 */
#define PLOT_H_OK(h) ((h) % SCOPE_GRID_DIVS == 0 && \
                      ((h) / SCOPE_GRID_DIVS * 256 + (h) / 2) / (h) == (int)SCOPE_CAL_COUNTS_PER_DIV)
_Static_assert(PLOT_H_OK(SCOPE_PLOT_BOT_SHORT - SCOPE_PLOT_TOP) && PLOT_H_OK(SCOPE_PLOT_H_MAX),
               "the grid must divide the plot exactly, and its pitch match "
               "SCOPE_CAL_COUNTS_PER_DIV — or the volts/div labels are wrong");
_Static_assert(SCOPE_PLOT_BOT_TALL <= LCD_HEIGHT, "the tall plot must fit the screen");
_Static_assert(SCOPE_PLOT_BOT_SHORT + SCOPE_STRIP_H == SOFTKEY_BAR_Y,
               "the plot and the measurement strip must end where the softkey bar starts");
_Static_assert(PERSIST_HEIGHT == SCOPE_PLOT_H_MAX,
               "persistence rows must cover the tallest plot and no more");

/* The cal table is indexed by the frontend range index, so its length and
 * the UI's range count are the same quantity counted twice. */
_Static_assert(SCOPE_CAL_RANGE_COUNT == VDIV_COUNT,
               "scope_cal range table length must match VDIV_COUNT");

/* The horizontal counterpart: one sample per screen column, vertical grid
 * every 32 px, so a division is 32 samples. If either changes, the seconds/div
 * label and every frequency silently start meaning something else. */
_Static_assert(SCOPE_TIMEBASE_SAMPLES_PER_DIV == 32.0f,
               "grid pitch no longer matches SCOPE_TIMEBASE_SAMPLES_PER_DIV");
_Static_assert(SCOPE_TIMEBASE_CODE_COUNT == TIMEBASE_COUNT,
               "timebase rate table length must match TIMEBASE_COUNT");

/* The cursor readout converts a pixel delta into a sample delta with this,
 * and it is true only because draw_channel_trace() and the compositor
 * plot buf[x] at column x. Decimating or interpolating the plot without
 * changing this would silently rescale every cursor dt. */
_Static_assert(SCOPE_CURSOR_SAMPLES_PER_PIXEL == 1.0f,
               "the plot no longer draws one sample per column — "
               "cursor dt and 1/dt would be wrong");

/*
 * Mask readout: the right half of the strip's CH2 row while a mask exists.
 * Below the plot, so the compositor never paints over it, and refreshed on
 * its own epoch from main.c (scope_ui_mask_slot_refresh) -- a pass/fail
 * counter must never sit stale waiting for a full repaint. A SKIP is shown
 * as such: a frozen PASS count over records that are no longer being judged
 * would be the project's signature stable-plausible-wrong number.
 */
#define MASK_SLOT_X ((uint16_t)(SCOPE_STRIP_CELL_X0 + 2u * SCOPE_STRIP_CELL_W))
#define MASK_SLOT_Y ((uint16_t)(SCOPE_STRIP_Y + SCOPE_STRIP_ROW_H))
#define MASK_SLOT_W ((uint16_t)(LCD_WIDTH - MASK_SLOT_X))

static const char *mask_skip_short(mask_pf_reason_t r)
{
    switch (r) {
    case MASK_PF_R_STALE:       return "stale";
    case MASK_PF_R_UNTRIGGERED: return "free-run";
    case MASK_PF_R_NOT_ORDERED: return "no seam";
    case MASK_PF_R_NO_ANCHOR:   return "no trig";
    case MASK_PF_R_SETTINGS:    return "settings";
    case MASK_PF_R_SPAN:        return "span";
    case MASK_PF_R_CLIPPED:     return "clipped";
    default:                    return "?";
    }
}

static void draw_mask_slot(const theme_t *th)
{
    scope_mask_summary_t m;
    scope_mask_summary(&m);
    char b[32];
    uint16_t c = th->text_secondary;
    const uint16_t x = MASK_SLOT_X, y = MASK_SLOT_Y;

    if (m.state == MASK_PF_TEACHING) {
        if (m.teach_last_reject != MASK_PF_R_OK)
            snprintf(b, sizeof(b), "MASK teach %u/%u %s", (unsigned)m.teach_got,
                     (unsigned)m.teach_target, mask_skip_short(m.teach_last_reject));
        else
            snprintf(b, sizeof(b), "MASK teach %u/%u", (unsigned)m.teach_got,
                     (unsigned)m.teach_target);
        c = th->highlight;
    } else if (m.hold) {
        snprintf(b, sizeof(b), "FAIL %lu/%lu HOLD-OK", (unsigned long)m.failed,
                 (unsigned long)m.tested);
        c = th->warning;
    } else if (m.last.verdict == MASK_PF_V_SKIP) {
        snprintf(b, sizeof(b), "MASK skip: %s", mask_skip_short(m.last.reason));
        c = th->highlight;
    } else if (m.tested == 0u) {
        snprintf(b, sizeof(b), "MASK ready");
        c = th->success;
    } else {
        snprintf(b, sizeof(b), "P%lu F%lu", (unsigned long)m.passed,
                 (unsigned long)m.failed);
        c = (m.last.verdict == MASK_PF_V_FAIL) ? th->warning : th->success;
    }
    font_draw_string_box(x, y, MASK_SLOT_W, b, c, th->background, &font_small, FONT_ALIGN_LEFT);
}

/*
 * The measurement strip.
 *
 * Until 2026-08-13 the badges here printed the string literals "1.00kHz",
 * "707mV", "50.0%" and "1.00ms" -- four numbers that had never touched an
 * ADC sample. What is shown now is measured from the live record, in the
 * units this instrument can defend (scope_measure.h, scope_strip.h):
 *
 *   amplitudes  VOLTS wherever scope_cal.c has a bench-measured volts per
 *               count for that CHANNEL on that range; honest ADC counts
 *               ("Ncnt") where it has none; "clip" from a record on a rail.
 *   Freq        Hz from the SPECTRAL estimator (scope_freq.c) on measured
 *               timebase codes; it declines rather than guess, with a short
 *               hold (below). "--" on unmeasured codes.
 *   Per         1/Freq while that estimate stands, else SAMPLES between
 *               mid-level crossings, never converted (EXP-13).
 *   Rise/Fall   10-90% in samples, times the measured sample interval.
 *
 * Since slice 2 of the softkey UI (2026-12-16) both channels get the full
 * set, in a strip below the plot (U03: CH2's trace used to run under two
 * rows of badges). With DISPLAY_PIPELINE, scope_timing.inc schedules
 * voltage and timing work separately against the pinned capture.
 */

/* Synchronous fallback. Freq hold, per channel. History, because it is the whole justification:
 * Freq = fs / period_samples measured +1.6% to +112% against a known drive
 * (EXP-13). EXP-16 showed that a fifth to a half of capture records are
 * TORN, with their spectral energy smeared over ~6 bins, and that this
 * cannot be screened out in advance -- it has to be detected per record,
 * which scope_freq does: against 72 bench captures it answers 54% of the
 * time, is within 3.4% when it does, and is never wrong. The reading is
 * HELD across a short run of refusals so the cell does not strobe at the
 * tearing rate; after FREQ_HOLD_FRAMES refusals it blanks, because a stale
 * number with no expiry is a wrong number that used to be right. */
static float    g_freq_hz[2];
static uint16_t g_freq_stale[2];
static bool     g_freq_fs_low[2];

/* An FS_LOW refusal (#120) is not held: it is not a torn record between
 * good ones but a reading the estimator says may be a fold, and holding the
 * last number would show exactly that. It blanks at once and sets
 * `*fs_low`, which the cell shows as "fs low". */
static float strip_freq(uint8_t ch, bool have, const volatile uint8_t *buf, float fs,
                        bool *fs_low)
{
    _Static_assert(FPGA_ADC_BUF_SIZE == SCOPE_FREQ_MAX_N,
                   "estimator window must match the capture buffer");
    bool fe = false;
    scope_freq_t fr = { 0 };
    if (have && fs > 0.0f) {
        /* Generation retry (P0.2): a commit landing mid-estimate re-runs the
         * estimate on the settled frame instead of burning a hold frame. */
        for (int attempt = 0; attempt < 3; attempt++) {
            uint32_t g0 = view_gen();
            fe = scope_freq_estimate((const uint8_t *)buf, FPGA_ADC_BUF_SIZE, fs, &fr);
            if ((g0 & 1u) == 0u && view_gen() == g0)
                break;
            fe = false;
            fr.why = SCOPE_FREQ_WHY_TORN;
        }
    }
    if (fe) {
        g_freq_hz[ch] = fr.hz;
        g_freq_stale[ch] = 0u;
        g_freq_fs_low[ch] = false;
    } else if (!have || fs <= 0.0f) {
        g_freq_hz[ch] = 0.0f;               /* no record or no rate: nothing to hold */
        g_freq_fs_low[ch] = false;
    } else if (fr.why == SCOPE_FREQ_WHY_FS_LOW) {
        g_freq_hz[ch] = 0.0f;
        g_freq_stale[ch] = FREQ_HOLD_FRAMES;
        g_freq_fs_low[ch] = true;
    } else if (g_freq_stale[ch] < FREQ_HOLD_FRAMES) {
        g_freq_stale[ch]++;
        g_freq_fs_low[ch] = false;          /* a torn or too-slow record: not fs low */
    } else {
        g_freq_hz[ch] = 0.0f;
        g_freq_fs_low[ch] = false;
    }
    *fs_low = g_freq_fs_low[ch] && g_freq_hz[ch] <= 0.0f;
    return g_freq_hz[ch];
}

static void strip_gather(const scope_state_t *ss, uint8_t ch, scope_strip_input_t *in)
{
    const channel_state_t *c = ch ? &ss->ch2 : &ss->ch1;
    const volatile uint8_t *buf = ch ? view_ch2() : view_ch1();
    memset(in, 0, sizeof *in);
    in->enabled = c->enabled;
    if (!c->enabled)
        return;
    in->k = scope_cal_volts_per_count((uint8_t)(ch + 1u), c->vdiv_idx);
#ifdef CH1_STREAM
    if (!ch && scope_strip_preset_get()==SCOPE_STRIP_COUNTER) {
#ifdef FPGA_WATERFALL
        in->counter=displayed_counter;
#endif
        return;
    }
    if (scope_strip_preset_get() == SCOPE_STRIP_DC) {
        if (!view_ready() || !buf) return;
        /* Use one coherent record, including the fractional plane when
         * averaging. A failed retry leaves the row blank for this frame. */
        for (int attempt = 0; attempt < 3; ++attempt) {
            uint32_t gen = view_gen();
            if (gen & 1u) continue;
            bool ok = scope_dc_measure(&in->dc, buf, view_frac(buf), FPGA_ADC_BUF_SIZE,
                                       fpga_factory_zero_q8(ch), (int)FPGA_ADC_OFFSET, in->k,
                                       c->coupling == COUPLING_DC, view_peak());
            if (gen == view_gen()) {
                in->have = ok;
                break;
            }
        }
        return;
    }
#endif
    in->peak = view_peak();
#ifdef DISPLAY_PIPELINE
    if (!view_ready() || !buf) return;
    uint8_t preset = scope_strip_preset_get();
    in->fs = scope_timebase_sample_rate(display_timebase());
    if (timing_task || preset == SCOPE_STRIP_LEVELS) {
        timing_row_t *r = &timing[ch];
        if (preset == SCOPE_STRIP_TIMING && !in->peak) {
            in->m = r->m;
            in->fs = r->rate;
        } else {
            scope_measure_levels((const uint8_t *)buf, FPGA_ADC_BUF_SIZE, &in->m);
            scope_measure_refine((const uint8_t *)buf, (const int8_t *)view_frac(buf),
                                 FPGA_ADC_BUF_SIZE, &in->m);
            if (preset == SCOPE_STRIP_BASIC) {
                in->m.level_valid &= r->m.level_valid;
                in->m.duty_pct = r->m.duty_pct;
            }
        }
        in->have = in->m.valid;
        in->hz = r->clock.hz;
        in->fs_low = r->clock.low;
        return;
    }
    scope_measure_record((const uint8_t *)buf, FPGA_ADC_BUF_SIZE, &in->m);
    scope_measure_refine((const uint8_t *)buf, (const int8_t *)view_frac(buf),
                         FPGA_ADC_BUF_SIZE, &in->m);
    in->have = in->m.valid;
#else
    in->have = measure_live_channel(buf, &in->m);
#endif
    in->peak = in->peak || view_peak();   /* either side of the pass */
#ifndef DISPLAY_PIPELINE
    in->fs = scope_timebase_sample_rate(ss->timebase_idx);
#endif
    if (scope_strip_preset_get() != SCOPE_STRIP_LEVELS)
        in->hz = strip_freq(ch, in->have && !in->peak, buf, in->fs, &in->fs_low);
}

#if defined(DISPLAY_PIPELINE) && defined(FEATURE_FFT)
static scope_strip_cache_t *spectrum_strip(void);
#endif
static void draw_strip(const scope_state_t *ss, const theme_t *th)
{
    if (!scope_bars_shown()) return;        /* it comes and goes with the softkey bar */
    scope_strip_input_t in;
    const bool mask = (scope_mask_state() != MASK_PF_EMPTY);
#if defined(DISPLAY_PIPELINE) && defined(FEATURE_FFT)
    scope_strip_cache_use(scope_view == SCOPE_VIEW_TIME ? &time_strip : spectrum_strip());
#endif
    for (unsigned ch=0; ch<2; ++ch) {
#ifdef DISPLAY_PIPELINE
        uint32_t started = DWT->CYCCNT;
#endif
        strip_gather(ss, ch, &in);
#ifdef DISPLAY_PIPELINE
#ifdef CH1_STREAM
        if (in.have && scope_strip_preset_get()!=SCOPE_STRIP_TIMING)
            ++measure_stats.levels[ch];
        measure_stats.voltage_us = (DWT->CYCCNT-started)/240u;
#endif
#endif
        scope_strip_draw_row(ch, &in, ch && mask ? 2u : SCOPE_STRIP_CELLS, th);
    }
#if defined(DISPLAY_PIPELINE) && defined(FEATURE_FFT)
    scope_strip_cache_use(NULL);
#endif
    if (mask)
        draw_mask_slot(th);        /* the right half of the CH2 row */
}

void scope_ui_mask_slot_refresh(void)
{
    if (!scope_bars_shown()) return;
    if (scope_mask_state() == MASK_PF_EMPTY)
        draw_strip(scope_state_get(), theme_get());   /* mask just cleared: the CH2 row's cells come back */
    else
        draw_mask_slot(theme_get());
}

/* ═══════════════════════════════════════════════════════════════════
 * Quick-change popup overlay
 * ═══════════════════════════════════════════════════════════════════ */

void draw_fpga_design_notice(void)
{
    const theme_t *th = theme_get();
    const uint16_t x = 20, w = LCD_WIDTH - 40, y = (uint16_t)(SCOPE_TOP + 30), h = 74;
    lcd_fill_rect(x, y, w, h, th->warning);
    lcd_fill_rect(x + 1, y + 1, w - 2, h - 2, th->background);
    font_draw_string_center(LCD_WIDTH / 2, (uint16_t)(y + 8), "Old FPGA design running",
                            th->warning, th->background, &font_medium);
    font_draw_string_center(LCD_WIDTH / 2, (uint16_t)(y + 34), "Switch off and unplug USB.",
                            th->text_primary, th->background, &font_small);
    font_draw_string_center(LCD_WIDTH / 2, (uint16_t)(y + 52), "When the screen is dark, switch on again.",
                            th->text_primary, th->background, &font_small);
}

static void draw_popup_box(const theme_t *th)
{
    /* Dark box with border */
    lcd_fill_rect(POPUP_X, POPUP_Y, POPUP_W, POPUP_H, th->background);
    /* Top/bottom border */
    lcd_fill_rect(POPUP_X, POPUP_Y, POPUP_W, 1, th->highlight);
    lcd_fill_rect(POPUP_X, POPUP_Y + POPUP_H - 1, POPUP_W, 1, th->highlight);
    /* Left/right border */
    lcd_fill_rect(POPUP_X, POPUP_Y, 1, POPUP_H, th->highlight);
    lcd_fill_rect(POPUP_X + POPUP_W - 1, POPUP_Y, 1, POPUP_H, th->highlight);

    /* Centered text */
    font_draw_string_center(LCD_WIDTH / 2, POPUP_Y + 10, popup_text,
                            th->text_primary, th->background, &font_large);
    popup_painted = true;
}

static void draw_popup(const theme_t *th)
{
    if (popup_frames == 0) return;
    AGE_POPUP();
    draw_popup_box(th);
}

/*
 * Popup upkeep for the flicker-free path.
 *
 * Until 2026-08-19 an active popup set `q.force`, which pinned the renderer
 * to the full clear-then-redraw for the popup's whole ~500 ms life — so the
 * cost of showing a two-word box was ten full-screen blanks, and the box
 * itself strobed along with the trace. The popup was not flickering despite
 * the redraw; it was causing it.
 *
 * Now the compositor treats the popup rectangle as a hole (it is the one
 * layer it cannot recompute per pixel, because of the glyphs), paints the box
 * exactly once, and repaints the band underneath on the first frame after the
 * countdown expires. No full redraw is needed at either end.
 */
void scope_popup_overlay_tick(void)
{
    if (popup_frames == 0) return;
    if (!popup_painted)
        draw_popup_box(theme_get());
    AGE_POPUP();
}

/* ═══════════════════════════════════════════════════════════════════
 * Demo waveform (sine + square)
 * ═══════════════════════════════════════════════════════════════════ */

/* The full redraw, live compositor, masks, cursors and trigger marker
 * all share the same vertical projection. A one-count noise step must
 * have the same height when a popup forces a different rendering path. */
/* mask_ch is the channel this band draws (0/1). When a finished mask
 * covers it, the fit also spans the mask's extent, so the bounds drawn over
 * the trace stay on the glass instead of clamping to the band edge. Every
 * caller passes the channel it draws -- trace, compositor, trigger marker --
 * so all three keep agreeing on the scale. */
static void trace_map_prep(trace_map_t *a, const volatile uint8_t *buf,
                         int16_t y_top, int16_t y_bot, int8_t mask_ch)
{
    uint16_t n = (LCD_WIDTH < 512u) ? (uint16_t)LCD_WIDTH : 512u;
    const volatile int8_t *fr = view_frac(buf);
    int mn = 255 * 256, mx = 0;
    for (uint16_t x = 0; x < n; x++) {
        int sv = avg_fine(buf, fr, x);
        if (sv < mn) mn = sv;
        if (sv > mx) mx = sv;
    }
    uint8_t elo, ehi;
    if (mask_ch >= 0 && scope_mask_extent((uint8_t)mask_ch, &elo, &ehi)) {
        if (elo * 256 < mn) mn = elo * 256;
        if (ehi * 256 > mx) mx = ehi * 256;
    }
    const scope_state_t *ss = scope_state_get();
    const uint8_t range = mask_ch == 1 ? ss->ch2.vdiv_idx : ss->ch1.vdiv_idx;
    scope_graticule_t mode = ss->graticule;
    if (mode != GRATICULE_AUTO && !scope_cal_true_scale_ok(mask_ch + 1, range))
        mode = GRATICULE_AUTO;
    *a = trace_map_make(mode, y_top, y_bot, SCOPE_H, mn, mx, fr);
#ifdef CH1_STREAM
    if (mode == GRATICULE_TRUE && mask_ch >= 0) {
        trace_map_zero(a, fpga_factory_zero_q8((uint8_t)mask_ch), (int)FPGA_ADC_OFFSET);
        if (y_bot - y_top < SCOPE_H) {
            /* Include peaks outside the on-screen window. A change in
             * trigger alignment must not move ground on a steady tone. */
            const volatile uint8_t *record = mask_ch ? view_ch2() : view_ch1();
            const volatile int8_t *frac = view_frac(record);
            for (unsigned i = 1; i < FPGA_ADC_BUF_SIZE; ++i) {
                int v = avg_fine(record, frac, i);
                if (v < mn) mn = v;
                if (v > mx) mx = v;
            }
            trace_map_place_zero(a, mn, mx);
        }
    }
#endif
    if (mask_ch >= 0 && mask_ch < 2) {
        ground_shift[mask_ch] = mode == GRATICULE_TRUE ? a->origin_y - (y_top + y_bot) / 2 : 0;
        a->origin_y += pan_y[mask_ch];
    }
}

/* Cursors use the scale of the band that was actually drawn. */
typedef struct {
    bool    on;
    int16_t y_top, y_bot;
    float   counts_per_pixel;
    uint8_t channel;            /* 1 or 2 */
    uint8_t range_idx;
} vband_t;

static vband_t g_vband[2];

static void vband_clear(void)
{
    g_vband[0].on = false;
    g_vband[1].on = false;
}

static void vband_note(uint8_t slot, uint8_t channel, uint8_t range_idx,
                       int16_t y_top, int16_t y_bot, float counts_per_pixel)
{
    if (slot > 1u) return;
    g_vband[slot].on               = (counts_per_pixel > 0.0f);
    g_vband[slot].y_top            = y_top;
    g_vband[slot].y_bot            = y_bot;
    g_vband[slot].counts_per_pixel = counts_per_pixel;
    g_vband[slot].channel          = channel;
    g_vband[slot].range_idx        = range_idx;
}

/*
 * Where the HARDWARE trigger fires, on the glass.
 *
 * The FPGA compares the ADC against reg 0x08 but the record carries ADC - 28,
 * so the crossing that fires sits at (code - 28) in record units: measured on
 * ranges 5 and 7 at six levels (EXP-55/56, median 28) and the same constant
 * as stock's FPGA_ADC_OFFSET. That record code is mapped through the SAME
 * projection the trigger-source trace is drawn with, so the line sits on the
 * trace where NORMAL would fire. Outside the trace's span it clamps to the
 * band edge (trace_y's clamp), which on screen reads as "level is above /
 * below the signal" -- exactly the case where NORMAL holds.
 *
 * The code is the one fpga.c records as written (fpga_acq_trig_q4_get),
 * not recomputed from the UI level: report the wire, not the intent.
 *
 * A band with no data falls back to the old pixel convention.
 */
static uint16_t scope_soft_trigger_offset(const scope_state_t *ss,
                                          const volatile uint8_t *src_buf);

static int16_t trigger_marker_y(const scope_state_t *ss, const trace_map_t *a)
{
    if (a == NULL || !a->on)
        return (int16_t)(SCOPE_MID_Y - ss->trigger.level * SCOPE_H / SCOPE_LEVEL_SPAN);
    int32_t rec = view_q4() * 16 + (int32_t)FPGA_ADC_OFFSET * 256;    /* 1/256 counts */
    if (rec < 0)         rec = 0;
    if (rec > 255 * 256) rec = 255 * 256;
    return trace_y_fine(a, (int)rec);
}

/* Full-path variant: rebuild the trigger source's projection exactly as
 * draw_demo_waveform() will (same soft-trigger offset, same band split). */
static int16_t trigger_marker_y_full(const scope_state_t *ss)
{
    const volatile uint8_t *b1 = view_ch1();
    const volatile uint8_t *b2 = view_ch2();
    if (!view_ready() || b1 == NULL || b2 == NULL)
        return trigger_marker_y(ss, NULL);
    const bool src2 = display_source_ch2(ss);
    const bool c1 = ss->ch1.enabled, c2 = ss->ch2.enabled;
    const volatile uint8_t *src = src2 ? b2 : b1;
    uint16_t toff = scope_soft_trigger_offset(ss, src);
    trace_map_t a = {0};
    if (c1 && c2)
        trace_map_prep(&a, src + toff, src2 ? (int16_t)(SCOPE_MID_Y + 1) : (int16_t)SCOPE_TOP,
                                     src2 ? (int16_t)SCOPE_BOT : (int16_t)(SCOPE_MID_Y - 1),
                     src2 ? 1 : 0);
    else if (src2 ? c2 : c1)
        trace_map_prep(&a, src + toff, SCOPE_TOP, SCOPE_BOT, src2 ? 1 : 0);
    return trigger_marker_y(ss, &a);
}

/*
 * Mask pass/fail overlay (docs/specs/scope/mask-pass-fail.md).
 *
 * The verdict is computed in the acquisition task (scope_mask.c); this only
 * PAINTS it, per column, from the result already recorded -- no analysis on
 * the display path. Painted only when the window is on the HARDWARE anchor
 * (g_trig_anchor == 2: the alignment the mask was taught on) and only for the
 * frame generation that was actually judged; anything else draws as if there
 * were no mask, rather than colouring a frame the verdict does not describe.
 *
 *   trace   CH1/CH2 trace pixels turn th->warning on columns that were
 *           outside the mask in that record.
 *   strip   3 px at the bottom of the live band over the masked span:
 *           green = passed, red = this column failed, dotted red = the record
 *           failed elsewhere, dotted amber = refused (SKIP), amber = teaching.
 */
static uint8_t  g_trig_anchor = 0;        /* see scope_soft_trigger_offset() */
static int16_t  g_trig_x_actual = -1;     /* on the glass, or -1 */
static int32_t  g_trig_x_true = -1;       /* the same without the limits of the glass */
static int8_t   g_trig_side = 0;          /* trigger off the screen: -1 left, +1 right */

/* Rows [*lo, *hi) below SCOPE_TOP the trigger-position marker takes in column
 * x: a triangle pointing at the trigger, or at the screen edge it is beyond. */
static void trig_marker_rows(int x, int *lo, int *hi)
{
    *lo = *hi = 0;
    if (g_trig_side) {
        const int e = g_trig_side < 0 ? x : LCD_WIDTH - 1 - x;
        if (e < 4) { *lo = 3 - e; *hi = 4 + e; }
    } else if (g_trig_x_actual >= 0) {
        int dx = x - g_trig_x_actual; if (dx < 0) dx = -dx;
        if (dx < 4) *hi = 4 - dx;
    }
}
static bool     g_mask_ov_on;
static bool     g_mask_bounds_on;
static uint32_t g_mask_ov_gen;

static void mask_overlay_begin(void)
{
    g_mask_ov_on = (g_trig_anchor == 2u) && g_trig_x_actual >= 0 &&
                   scope_mask_state() != MASK_PF_EMPTY;
    /* The bounds depend on the alignment, not on which record was judged,
     * so they are not gated on the generation: gating them would blink them
     * off for the frame between a commit and its verdict. */
    g_mask_bounds_on = g_mask_ov_on && scope_mask_state() == MASK_PF_READY;
    g_mask_ov_gen = view_gen();
}

/* Mask bounds for screen column x of channel ch, as two y values through the
 * band's own transform (yfn). Dotted: every other column. */
#define MASK_BOUND_DOT(x) (((x) & 1u) == 0u)

static inline bool mask_px_fail(int8_t ch, int x)
{
    return g_mask_ov_on && ch >= 0 &&
           scope_mask_column((uint8_t)ch, x, g_trig_x_actual, g_mask_ov_gen) == SCOPE_MASK_COL_FAIL;
}

/* Strip colour for column x, or 0 for none; *dotted = paint every other px. */
static uint16_t mask_strip_color(int x, const theme_t *th, bool *dotted)
{
    *dotted = false;
    if (!g_mask_ov_on) return 0;
    scope_mask_col_t a = scope_mask_column(0, x, g_trig_x_actual, g_mask_ov_gen);
    scope_mask_col_t b = scope_mask_column(1, x, g_trig_x_actual, g_mask_ov_gen);
    scope_mask_col_t k = (a > b) ? a : b;        /* enum order = severity */
    switch (k) {
    case SCOPE_MASK_COL_PASS:       return th->success;
    case SCOPE_MASK_COL_FAIL:       return th->warning;
    case SCOPE_MASK_COL_FAIL_FRAME: *dotted = true; return th->warning;
    case SCOPE_MASK_COL_SKIP:       *dotted = true; return th->highlight;
    case SCOPE_MASK_COL_TEACH:      return th->highlight;
    default:                        return 0;
    }
}

#define MASK_STRIP_H 3u

/* Full-path strip (the compositor paints the same rows per pixel). */
static void draw_mask_strip(const theme_t *th, uint16_t band_bot)
{
    if (!g_mask_ov_on) return;
    for (int x = 0; x < LCD_WIDTH; x++) {
        bool dotted;
        uint16_t c = mask_strip_color(x, th, &dotted);
        if (!c) continue;
        for (uint16_t y = band_bot - MASK_STRIP_H; y < band_bot; y++)
            if (!dotted || ((x + y) & 1u) == 0u)
                lcd_set_pixel((uint16_t)x, y, c);
    }
}

/* Returns the ADC counts one screen row was worth in the frame it just drew,
 * for the cursor readout. */
static float draw_channel_trace(const volatile uint8_t *buf, uint16_t color,
                                  int16_t y_top, int16_t y_bot, int8_t mask_ch)
{
    uint16_t n = (LCD_WIDTH < 512u) ? (uint16_t)LCD_WIDTH : 512u;
    trace_map_t a;
    trace_map_prep(&a, buf, y_top, y_bot, mask_ch);

    const uint16_t fail_c = theme_get()->warning;
    const uint16_t bnd_c  = theme_get()->text_secondary;
    int16_t prev_y = -1;
    for (uint16_t x = 0; x < n; x++) {
        int16_t y = trace_y_fine(&a, avg_fine(buf, a.fr, x));
        uint16_t cc = mask_px_fail(mask_ch, x) ? fail_c : color;
        uint8_t blo, bhi;
        if (g_mask_bounds_on && mask_ch >= 0 && MASK_BOUND_DOT(x) &&
            scope_mask_bound_at((uint8_t)mask_ch, x, g_trig_x_actual, &blo, &bhi)) {
            lcd_set_pixel(x, (uint16_t)trace_y(&a, blo), bnd_c);
            lcd_set_pixel(x, (uint16_t)trace_y(&a, bhi), bnd_c);
        }
        if (prev_y >= 0) {                  /* connect prev..cur vertically */
            int16_t a = prev_y < y ? prev_y : y;
            int16_t b = prev_y < y ? y : prev_y;
            for (int16_t v = a; v <= b; v++)
                lcd_set_pixel(x, (uint16_t)v, cc);
        } else {
            lcd_set_pixel(x, (uint16_t)y, cc);
        }
        prev_y = y;
    }

    return trace_counts_per_pixel(&a);
}

/* Software display trigger — the fix for the free-running "dancing" trace.
 *
 * Real scopes hold a waveform still by starting every sweep at the same point
 * on the wave: the moment the signal crosses a chosen level going a chosen
 * direction. We do that in software here — find that crossing in the trigger
 * source buffer and return its index, so the render window starts on a
 * repeatable phase. The offset is applied to BOTH channels so they stay
 * time-aligned. It never distorts the samples: it only chooses WHERE the drawn
 * window begins, so amplitude and frequency are untouched.
 *
 * 0 = free-run (disabled, NULL buffer, or no crossing found). "No crossing" is
 * the normal outcome when the level sits outside the signal, and free-running
 * then is exactly AUTO-mode behaviour.
 */
/* Where the trigger point landed on the glass in the last computed window:
 * column 0..319, or -1 when free-running. g_trig_anchor: 0 none, 1 soft
 * (midline crossing), 2 hardware (the level crossing nearest index 512 of a
 * time-ordered record). Read by the position marker and by `spi3 frame`. */
/* g_trig_x_actual / g_trig_anchor are declared with the mask overlay above
 * (it reads them); they start at -1 / 0 via scope_soft_trigger_offset(). */

/* The hardware trigger point of a time-ordered record: the crossing of the
 * level (code - 28, EXP-55/56) in the chosen direction nearest index 512,
 * within +/-48 (EXP-53: 501..520). Schmitt-armed like the soft trigger.
 * Returns the index or -1. */
static bool hw_trigger_anchor(const scope_state_t *ss, const volatile uint8_t *buf, int32_t *idx)
{
    /* Moved to trig_edge_anchor() 2026-10-03 so the mask test aligns on the
     * same crossing the glass does; behaviour unchanged. */
    return view_anchor(buf, ss->trigger.edge == TRIG_RISING, idx);
}

int32_t scope_trig_x(void)
{
    const scope_state_t *ss = scope_state_get();
    return trig_pos_at_rate(ss->trig_x, scope_timebase_sample_rate(ss->trig_x_tb),
                            scope_timebase_sample_rate(ss->timebase_idx));
}

void scope_trig_x_set(int32_t tx)
{
    scope_state_t *ss = scope_state_get();
    taskENTER_CRITICAL();                        /* the acquisition task reads the pair */
    ss->trig_x = trig_pos_clamp(tx, fpga_acq_pos_supported());
    ss->trig_x_tb = ss->timebase_idx;
    taskEXIT_CRITICAL();
}

/* The writer can calculate an offset without mutating the marker being
 * painted from an older capture. Both use the same seam guard and edge. */
typedef struct { int32_t x_actual,x_true,side,anchor; } alignment_t;
static uint16_t aligned_offset(const scope_state_t *ss,const volatile uint8_t *src_buf,
                             bool aligned,uint8_t source,alignment_t *out)
{
    out->x_actual = -1;
    out->x_true = -1;
    out->side = 0;
    out->anchor = 0;
    if (!ss->soft_trigger || src_buf == NULL)
        return 0;

    uint16_t draw_n = (LCD_WIDTH < 512u) ? (uint16_t)LCD_WIDTH : 512u;
    if (FPGA_ADC_BUF_SIZE <= draw_n)
        return 0;                                 /* no slack to slide */
    uint16_t max_start = (uint16_t)(FPGA_ADC_BUF_SIZE - draw_n);

    /* Horizontal position: the column the trigger point should land on. */
    const int32_t asked = scope_trig_x();
    int tx = (int)asked;
    if (tx < 8) tx = 8;
    if (tx > (int)draw_n - 8) tx = (int)draw_n - 8;

    /* 1. Hardware anchor (2026-09-22): a time-ordered record carries the
     *    hardware trigger at index 512, and the crossing nearest it IS the
     *    event that fired. Tested on the trigger SOURCE, not the buffer
     *    address: `spi3 frame` passes a snapshot copy, and an address test
     *    made the bench check exercise the fallback while the screen used the
     *    anchor (v17). Since 2026-12-16 reg 0x06 follows the source, so the
     *    anchor holds on CH2 too -- but only while the register in force
     *    agrees with the setting (a write that failed to park leaves CH1). */
    const uint8_t src_ui = (ss->trigger.source == TRIG_SRC_CH2) ? 1u : 0u;
    if (aligned && src_ui == source) {
        int32_t a;
        if (hw_trigger_anchor(ss, src_buf, &a)) {
            int32_t start = a - asked;
            if (start < 0) start = 0;
            if (start > (int32_t)max_start) start = (int32_t)max_start;
            out->x_true = a - start;
            if (out->x_true < 0)               out->side = -1;
            else if (out->x_true >= LCD_WIDTH) out->side = 1;
            else                                 out->x_actual = (int16_t)out->x_true;
            out->anchor = 2;
            return (uint16_t)start;
        }
    }
    /* The trigger was asked off the screen and this record has none: there is
     * no crossing to line up, so draw it as it came. */
    if (asked != (int32_t)tx)
        return 0;

    /* SEAM GUARD (EXP-22, 2026-09-03): the acquisition record is NOT always
     * time-contiguous at its edges. Saved-frame analysis found ~9-14-sample
     * phase discontinuities clustered at indices 32..96 (a stale head —
     * residue roughly one read cadence old, the same defect family as the
     * "reads are off by one byte" finding) and 864..928. A trigger crossing
     * fabricated at such a seam locks the trace to an arbitrary phase — at
     * 500 Hz it showed as frames flipping 180 degrees, ~11-sample p95 jitter,
     * indistinguishable from free-run. Every frame whose seam fell OUTSIDE
     * the drawn window locked to <0.1 sample, so the algorithm is sound and
     * the guard just keeps it off the bad data: start the search at
     * SEAM_GUARD, which also keeps the window [off, off+draw_n] clear of the
     * late seams for any signal above ~35 Hz at the slow timebases. The
     * underlying acquisition defect is filed, not fixed, by this.
     * The number itself lives in scope_record.h so the spectrum views skip
     * the same head (2026-09-15).
     * UPDATE 2026-12-16 (EXP-94): this path only runs for records that are
     * NOT time-ordered (the hardware anchor above takes the rest), and in
     * those the seam falls anywhere (index 67..1010 measured), not at the
     * head. Strobed records showed no head defect beyond sample 0, so the
     * guard is now 1 (scope_record.h); it never kept a free-run seam out. */
    const uint16_t SEAM_GUARD = SCOPE_RECORD_HEAD_SKIP;
    if (max_start <= SEAM_GUARD)
        return 0;

    /* Auto-level: base the threshold at the SIGNAL'S OWN midline, not a fixed
     * ADC 128. The capture is frequently not centred (e.g. mean 84, range
     * 34..136 on the bench), so a fixed 128 sits up near the peak where the
     * slope is shallow and the crossing jitters frame to frame — which reads on
     * screen as the trace dancing. The 50% level (min+max)/2 is the steep
     * mid-slope crossing and locks cleanly regardless of DC offset;
     * trigger.level then shifts it up/down from there (true-scale slope:
     * SCOPE_H px == 256 counts). Min/max over the guarded region only, so a
     * seam's glitch cannot skew the threshold either. */
    uint8_t mn = 255, mx = 0;
    for (uint16_t i = SEAM_GUARD; i < FPGA_ADC_BUF_SIZE; i++) {
        uint8_t s = src_buf[i];
        if (s < mn) mn = s;
        if (s > mx) mx = s;
    }
    if ((int)mx - (int)mn < 8)
        return 0;                                 /* ~flat: nothing to lock to */

    int thr = ((int)mn + (int)mx) / 2 + ((int)ss->trigger.level * 256) / SCOPE_LEVEL_SPAN;
    if (thr < (int)mn + 1) thr = (int)mn + 1;     /* keep it inside the signal */
    if (thr > (int)mx - 1) thr = (int)mx - 1;

    /* 2. Soft anchor: the midline crossing, searched so that the window
     *    [crossing - tx, crossing - tx + draw_n) stays inside the record and
     *    clear of the guarded head. */
    int idx = scope_measure_find_trigger((const uint8_t *)src_buf + SEAM_GUARD + tx,
                                         (uint16_t)(max_start - SEAM_GUARD),
                                         (uint8_t)thr,
                                         ss->trigger.edge == TRIG_RISING, 3u);
    if (idx <= 0)
        return 0u;
    int a = idx + SEAM_GUARD + tx;
    out->x_actual = (int16_t)tx;
    out->x_true = tx;
    out->anchor = 1;
    return (uint16_t)(a - tx);
}

static uint16_t trace_offset(const scope_state_t *ss, const volatile uint8_t *src,
                             bool ordered, uint8_t source, alignment_t *out, bool display)
{
    uint16_t base = aligned_offset(ss, src, ordered, source, out);
#ifdef DISPLAY_PIPELINE
    /* Retain the alignment of the published record on STOP. Changing
     * trigger settings then configures the next capture, not this event. */
    if ((uintptr_t)src - (uintptr_t)screen.sample < sizeof screen.sample) {
        static uint32_t generation;
        static uint16_t saved_base;
        static alignment_t saved;
        if (!ss->running && generation && generation == screen.id) {
            base = saved_base;
            *out = saved;
        } else {
            generation = screen.id;
            saved_base = base;
            saved = *out;
        }
    }
#endif
    if (display) aligned_start = base;
    int start = pan_start(base, pan_x, FPGA_ADC_BUF_SIZE, LCD_WIDTH);
    if (out->anchor) {
        out->x_true += (int)base - start;
        out->side = out->x_true < 0 ? -1 : out->x_true >= (int)LCD_WIDTH ? 1 : 0;
        out->x_actual = out->side ? -1 : (int16_t)out->x_true;
    }
    return (uint16_t)start;
}

static uint16_t scope_soft_trigger_offset(const scope_state_t *ss,
                                          const volatile uint8_t *src_buf)
{
    alignment_t result;
    bool ordered=fpga_acq_record_time_ordered();
    uint8_t source=fpga_acq_trig_source_get();
#ifdef DISPLAY_PIPELINE
    if ((uintptr_t)src_buf-(uintptr_t)screen.sample<sizeof screen.sample) {
        ordered=screen.ordered;
        source=screen.source;
    }
#endif
    uint16_t start=trace_offset(ss,src_buf,ordered,source,&result,true);
    g_trig_x_actual=result.x_actual;
    g_trig_x_true=result.x_true;
    g_trig_side=result.side;
    g_trig_anchor=result.anchor;
    return start;
}

int32_t scope_ui_trig_x_actual(void) { return g_trig_x_true; }
uint8_t scope_ui_trig_anchor(void)   { return g_trig_anchor; }

/* Exported for bench validation (`spi3 frame`): the offset the renderer would
 * start the drawn window at for the CURRENT scope state. Exporting the real
 * function rather than letting the host re-implement it is deliberate — a
 * host replica passing while the on-screen algorithm fails is exactly the
 * class of stable-wrong-number this project keeps paying for. */
uint16_t scope_ui_soft_trigger_offset(const volatile uint8_t *src_buf)
{
    return scope_soft_trigger_offset(scope_state_get(), src_buf);
}

void draw_demo_waveform(uint32_t frame)
{
    const theme_t *th = theme_get();
    const scope_state_t *ss = scope_state_get();

    /* Forget last frame's vertical scales before anything is drawn. A band
     * that is not plotted this frame — no capture, channel off, or the demo
     * waveform below, whose amplitude is decorative — must leave the cursor
     * with NO transform, so it reports pixels instead of converting through a
     * scale that belongs to a trace no longer on the screen. */
    vband_clear();
    g_mask_ov_on = false;          /* re-armed by mask_overlay_begin() on live data */

    /* Freeze waveform when stopped — hold the last running frame */
    static uint32_t frozen_frame = 0;
    if (ss->running) {
        frozen_frame = frame;
    }
    uint32_t draw_frame = ss->running ? frame : frozen_frame;

    /*
     * If FPGA has delivered real ADC data, render from the sample buffers.
     * Each buffer holds 512 samples (normal mode) as unsigned 8-bit values
     * with the MCU offset already applied. trace_map_prep uses the
     * same record coordinates for the zero line and trigger marker.
     */
    if (view_ready()) {
        /* Latch: once we've ever seen real ADC data, disable the
         * synthetic demo fallback permanently. */
        scope_mark_acquisition_ready();

        const volatile uint8_t *ch1_buf = view_ch1();
        const volatile uint8_t *ch2_buf = view_ch2();

        /* Re-triggering DISABLED — see note in demo waveform fallback.
         * TODO: re-enable once SPI3 protocol is confirmed working. */

        /* Time-domain render. If both channels are live, split the scope area
         * into top (CH1) and bottom (CH2) bands so the traces don't overlap;
         * a single live channel gets the whole area. */
        bool c1 = ss->ch1.enabled && ch1_buf != NULL;
        bool c2 = ss->ch2.enabled && ch2_buf != NULL;

        /* Software trigger: find the phase on the trigger SOURCE channel and
         * shift both channels' render windows by the same offset, so the trace
         * stops free-running (dancing) while staying time-aligned. */
        const volatile uint8_t *trig_src =
            (display_source_ch2(ss) && ch2_buf) ? ch2_buf :
            (ch1_buf ? ch1_buf : ch2_buf);
        uint16_t toff = scope_soft_trigger_offset(ss, trig_src);
        mask_overlay_begin();
        const volatile uint8_t *b1 = (ch1_buf != NULL) ? ch1_buf + toff : NULL;
        const volatile uint8_t *b2 = (ch2_buf != NULL) ? ch2_buf + toff : NULL;

        /* Whatever transform each band ends up drawn with is recorded for the
         * cursor readout — see vband_note(). */
        if (c1 && c2) {
            vband_note(0u, 1u, ss->ch1.vdiv_idx, SCOPE_TOP, SCOPE_MID_Y - 1,
                       draw_channel_trace(b1, th->ch1, SCOPE_TOP, SCOPE_MID_Y - 1, 0));
            vband_note(1u, 2u, ss->ch2.vdiv_idx, SCOPE_MID_Y + 1, SCOPE_BOT,
                       draw_channel_trace(b2, th->ch2, SCOPE_MID_Y + 1, SCOPE_BOT, 1));
        } else if (c1) {
            vband_note(0u, 1u, ss->ch1.vdiv_idx, SCOPE_TOP, SCOPE_BOT,
                       draw_channel_trace(b1, th->ch1, SCOPE_TOP, SCOPE_BOT, 0));
        } else if (c2) {
            vband_note(0u, 2u, ss->ch2.vdiv_idx, SCOPE_TOP, SCOPE_BOT,
                       draw_channel_trace(b2, th->ch2, SCOPE_TOP, SCOPE_BOT, 1));
        }
        return;
    }

    /* ── Fallback: synthetic demo waveform (no FPGA data yet) ──────
     *
     * Only rendered if acquisition has NEVER produced real data. Once
     * the latch flips, we leave the grid empty instead — otherwise a
     * transient FPGA stall would flash fake waveforms on top of a
     * stopped trace, which is worse than an empty screen. */
    if (scope_acquisition_ready() || !SCOPE_DEMO_REACHABLE) {
        return;
    }

    /* SPI3 acquisition triggers are now fired from main.c display loop
     * with 500ms warmup delay and early-abort safety. See main.c and
     * fpga_acquisition_task() for the crash-protection logic. */

    /* Mark the trace as synthetic ON the trace. The badge legend says the
     * same thing at the bottom of the screen, but the waveform is what
     * catches the eye and it is the thing that is not real. */
    font_draw_string(4, SCOPE_TOP + 14, "DEMO", th->warning, th->warning,
                     &font_small);

    static const int8_t sin_lut[64] = {
         0, 10, 19, 29, 38, 47, 56, 63, 71, 77, 83, 88, 92, 96, 98, 99,
        100, 99, 98, 96, 92, 88, 83, 77, 71, 63, 56, 47, 38, 29, 19, 10,
         0,-10,-19,-29,-38,-47,-56,-63,-71,-77,-83,-88,-92,-96,-98,-99,
       -100,-99,-98,-96,-92,-88,-83,-77,-71,-63,-56,-47,-38,-29,-19,-10,
    };

    /* CH1: sine wave — scale based on vdiv index */
    if (ss->ch1.enabled) {
        int16_t ch1_center = SCOPE_MID_Y - ss->ch1.position + pan_y[0];
        int16_t amplitude = 40 - (int16_t)(ss->ch1.vdiv_idx * 2);
        if (amplitude < 10) amplitude = 10;

        for (uint16_t x = 0; x < LCD_WIDTH; x++) {
            uint8_t idx = (uint8_t)((x * 4 + draw_frame) & 0x3F);
            int16_t y = ch1_center - (sin_lut[idx] * amplitude / 100);
            if (y >= SCOPE_TOP && y < SCOPE_BOT) {
                lcd_set_pixel(x, (uint16_t)y, th->ch1);
                if (y + 1 < SCOPE_BOT)
                    lcd_set_pixel(x, (uint16_t)(y + 1), th->ch1);
            }
        }
    }

    /* CH2: square wave */
    if (ss->ch2.enabled) {
        int16_t ch2_center = SCOPE_MID_Y + 50 - ss->ch2.position + pan_y[1];

        for (uint16_t x = 0; x < LCD_WIDTH; x++) {
            uint8_t phase = (uint8_t)((x * 4 + draw_frame) & 0x3F);
            int16_t y = ch2_center + (phase < 32 ? -25 : 25);
            if (y >= SCOPE_TOP && y < SCOPE_BOT)
                lcd_set_pixel(x, (uint16_t)y, th->ch2);

            /* Vertical edges */
            if (x > 0) {
                uint8_t prev = (uint8_t)(((x - 1) * 4 + draw_frame) & 0x3F);
                if ((prev < 32) != (phase < 32)) {
                    int16_t y1 = ch2_center - 25;
                    int16_t y2 = ch2_center + 25;
                    for (int16_t yy = y1; yy <= y2; yy++) {
                        if (yy >= SCOPE_TOP && yy < SCOPE_BOT)
                            lcd_set_pixel(x, (uint16_t)yy, th->ch2);
                    }
                }
            }
        }
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Cursor measurement drawing
 * ═══════════════════════════════════════════════════════════════════ */

static void draw_vline_dashed(uint16_t x, uint16_t y_top, uint16_t y_bot,
                              uint16_t color, bool is_active)
{
    for (uint16_t y = y_top; y <= y_bot; y++) {
        if (is_active || ((y & 7) < 4))
            lcd_set_pixel(x, y, color);
    }
}

static void draw_hline_dashed(uint16_t y, uint16_t x_left, uint16_t x_right,
                              uint16_t color, bool is_active)
{
    for (uint16_t x = x_left; x <= x_right; x++) {
        if (is_active || ((x & 7) < 4))
            lcd_set_pixel(x, y, color);
    }
}

static void draw_cursors(void)
{
    const scope_state_t *ss = scope_state_get();
    const cursor_state_t *c = &ss->cursor;
    const theme_t *th = theme_get();

    if (c->mode == CURSOR_OFF) return;

    uint16_t color_active   = th->highlight;
    uint16_t color_inactive = th->text_secondary;

    if (c->mode == CURSOR_VERTICAL || c->mode == CURSOR_BOTH) {
        bool v1_active = (c->active == CURSOR_SEL_V1);
        bool v2_active = (c->active == CURSOR_SEL_V2);

        draw_vline_dashed(c->v1_x, SCOPE_TOP, SCOPE_BOT,
                          v1_active ? color_active : color_inactive, v1_active);
        draw_vline_dashed(c->v2_x, SCOPE_TOP, SCOPE_BOT,
                          v2_active ? color_active : color_inactive, v2_active);

        font_draw_string(c->v1_x > 12 ? c->v1_x - 10 : 0, SCOPE_TOP,
                         "V1", v1_active ? color_active : color_inactive,
                         v1_active ? color_active : color_inactive, &font_small);
        font_draw_string(c->v2_x > 12 ? c->v2_x - 10 : 0, SCOPE_TOP,
                         "V2", v2_active ? color_active : color_inactive,
                         v2_active ? color_active : color_inactive, &font_small);
    }

    if (c->mode == CURSOR_HORIZONTAL || c->mode == CURSOR_BOTH) {
        bool h1_active = (c->active == CURSOR_SEL_H1);
        bool h2_active = (c->active == CURSOR_SEL_H2);

        draw_hline_dashed(c->h1_y, 0, LCD_WIDTH - 1,
                          h1_active ? color_active : color_inactive, h1_active);
        draw_hline_dashed(c->h2_y, 0, LCD_WIDTH - 1,
                          h2_active ? color_active : color_inactive, h2_active);

        font_draw_string_right(LCD_WIDTH - 1,
                               c->h1_y > SCOPE_TOP + 2 ? c->h1_y - 13 : c->h1_y + 2,
                               "H1", h1_active ? color_active : color_inactive,
                               h1_active ? color_active : color_inactive, &font_small);
        font_draw_string_right(LCD_WIDTH - 1,
                               c->h2_y > SCOPE_TOP + 2 ? c->h2_y - 13 : c->h2_y + 2,
                               "H2", h2_active ? color_active : color_inactive,
                               h2_active ? color_active : color_inactive, &font_small);
    }

    /*
     * Delta readout.
     *
     * Nothing here converts anything itself. The pixel deltas are turned into
     * real units by scope_cursor.c, which reads the SAME measured tables the
     * status bar and the measurement badges read — scope_timebase.c for the
     * sample rate and scope_cal.c for the per-(channel,range) gain — and
     * refuses to name a unit when the table has no entry.
     *
     * What the axes are worth, and why each is exact:
     *
     *   horizontal — the plot draws buf[x] at column x, so dx pixels IS dx
     *                samples (asserted at the top of this file). Seconds need
     *                the reg-0x01 rate; without one the readout stays in
     *                samples.
     *   vertical   — pixels-per-count is whatever the renderer used for the
     *                band the cursors are in, recorded by vband_note() as it
     *                draws. In autofit mode this changes as the renderer
     *                rescales from each record's own min/max. Volts then need
     *                the range's gain; without one the readout stays in
     *                counts, and without even a transform it stays in pixels.
     *
     * Until 2026-09-12 this read two floats in cursor_state_t that nothing
     * ever updated: 10 ms across the screen and 8 V down it, seeded once at
     * init. Every dt and dV the instrument had ever printed came from those
     * two numbers. They were zeroed in August, which made the readout honest
     * but left it disconnected from the tables that had just been measured.
     * The floats are gone; there is no second copy of either constant now.
     */
    uint16_t badge_y = SCOPE_VIS_BOT - 28;
    uint16_t badge_x = 4;
    char buf[24];
    char label[40];

    if (c->mode == CURSOR_VERTICAL || c->mode == CURSOR_BOTH) {
        const int32_t dx = (int32_t)c->v2_x - (int32_t)c->v1_x;

        /* ss->timebase_idx IS the reg-0x01 code — the same field the status
         * bar labels and the Freq badge derive from, so the three cannot
         * disagree about what rate is in force. */
        uint8_t rate=ss->timebase_idx;
#ifdef DISPLAY_PIPELINE
        rate=display_timebase();
#endif
        scope_cursor_reading_t dt = scope_cursor_delta_t(rate, dx);
        scope_cursor_format(&dt, buf, sizeof(buf));
        snprintf(label, sizeof(label), "dt=%s", buf);
        lcd_fill_rect(badge_x, badge_y, 100, 13, th->background);
        font_draw_string(badge_x, badge_y, label,
                         th->highlight, th->highlight, &font_small);

        scope_cursor_reading_t f = scope_cursor_one_over_dt(rate, dx);
        scope_cursor_format(&f, buf, sizeof(buf));
        snprintf(label, sizeof(label), "1/dt=%s", buf);
        lcd_fill_rect(badge_x, badge_y + 14, 100, 13, th->background);
        font_draw_string(badge_x, badge_y + 14, label,
                         th->highlight, th->highlight, &font_small);
    }

    if (c->mode == CURSOR_HORIZONTAL || c->mode == CURSOR_BOTH) {
        /* Second cursor minus first, the same convention dt uses (v2 - v1).
         * Screen y grows downward while volts grow upward, so H2 minus H1 in
         * volts is h1_y minus h2_y in pixels. */
        const int32_t dy = (int32_t)c->h1_y - (int32_t)c->h2_y;

        /*
         * Only a band that contains BOTH cursors can convert this. In split
         * (two-channel) mode each band can have its own scale, so a delta
         * spanning the two is not a voltage in either channel — it falls back
         * to pixels rather than picking one scale and hoping.
         */
        scope_cursor_vmap_t vm = { 0.0f, 0u, 0u };
        for (uint8_t i = 0u; i < 2u; i++) {
            const vband_t *b = &g_vband[i];
            if (!b->on) continue;
            if ((int16_t)c->h1_y < b->y_top || (int16_t)c->h1_y > b->y_bot) continue;
            if ((int16_t)c->h2_y < b->y_top || (int16_t)c->h2_y > b->y_bot) continue;
            vm.counts_per_pixel = b->counts_per_pixel;
            vm.channel          = b->channel;
            vm.range_idx        = b->range_idx;
            break;
        }

        scope_cursor_reading_t dv = scope_cursor_delta_v(&vm, dy);
        scope_cursor_format(&dv, buf, sizeof(buf));

        /* Name the channel when the number is a voltage: with two channels on
         * two ranges, "dV=1.20V" alone does not say which frontend measured
         * it. */
        if (dv.unit == SCOPE_CURSOR_UNIT_VOLTS)
            snprintf(label, sizeof(label), "dV%u=%s", vm.channel, buf);
        else
            snprintf(label, sizeof(label), "dV=%s", buf);

        uint16_t vbadge_x = (c->mode == CURSOR_BOTH) ? 120 : badge_x;
        lcd_fill_rect(vbadge_x, badge_y, 100, 13, th->background);
        font_draw_string(vbadge_x, badge_y, label,
                         th->highlight, th->highlight, &font_small);
    }

    /* Cursor mode indicator */
    {
        const char *mode_str;
        switch (c->mode) {
        case CURSOR_VERTICAL:    mode_str = "CUR:T"; break;
        case CURSOR_HORIZONTAL:  mode_str = "CUR:V"; break;
        case CURSOR_BOTH:        mode_str = "CUR:TV"; break;
        default:                 mode_str = ""; break;
        }
        font_draw_string_right(LCD_WIDTH - 4, SCOPE_VIS_BOT - 13,
                               mode_str, th->highlight, th->highlight, &font_small);
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Persistence overlay
 * ═══════════════════════════════════════════════════════════════════ */

#ifndef DISPLAY_PIPELINE
static void draw_persistence_overlay(uint32_t frame)
{
    if (!persist_enabled) return;

    /* Feed demo waveform y-values into persistence buffer */
    static const int8_t sin_lut_p[64] = {
         0, 10, 19, 29, 38, 47, 56, 63, 71, 77, 83, 88, 92, 96, 98, 99,
        100, 99, 98, 96, 92, 88, 83, 77, 71, 63, 56, 47, 38, 29, 19, 10,
         0,-10,-19,-29,-38,-47,-56,-63,-71,-77,-83,-88,-92,-96,-98,-99,
       -100,-99,-98,-96,-92,-88,-83,-77,-71,-63,-56,-47,-38,-29,-19,-10,
    };

    uint16_t y_vals[PERSIST_WIDTH];
    uint16_t y_center = SCOPE_H / 2;
    for (uint16_t px = 0; px < PERSIST_WIDTH; px++) {
        uint8_t idx = (uint8_t)((px * 4 + frame) & 0x3F);
        int16_t yv = (int16_t)(y_center - (sin_lut_p[idx] * 40 / 100));
        if (yv < 0) yv = 0;
        if (yv >= PERSIST_HEIGHT) yv = PERSIST_HEIGHT - 1;
        y_vals[px] = (uint16_t)yv;
    }
    persist_add_trace(y_vals, 0);
    persist_decay();

    const uint8_t *buf = persist_get_buffer();
    if (!buf) return;

    for (uint16_t y = 0; y < PERSIST_HEIGHT; y++) {
        for (uint16_t x = 0; x < PERSIST_WIDTH; x++) {
            uint8_t intensity = buf[y * PERSIST_WIDTH + x];
            if (intensity > 0) {
                uint16_t color = persist_intensity_to_color_ch1(intensity);
                if (color != 0x0000)
                    lcd_set_pixel(x, y + SCOPE_TOP, color);
            }
        }
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Math channel overlay
 * ═══════════════════════════════════════════════════════════════════ */

#endif
static void draw_math_waveform(uint32_t frame)
{
    if (!math_enabled) return;

    const theme_t *th = theme_get();

    static const int8_t sin_lut_m[64] = {
         0, 10, 19, 29, 38, 47, 56, 63, 71, 77, 83, 88, 92, 96, 98, 99,
        100, 99, 98, 96, 92, 88, 83, 77, 71, 63, 56, 47, 38, 29, 19, 10,
         0,-10,-19,-29,-38,-47,-56,-63,-71,-77,-83,-88,-92,-96,-98,-99,
       -100,-99,-98,-96,-92,-88,-83,-77,-71,-63,-56,-47,-38,-29,-19,-10,
    };

    int16_t ch_a[LCD_WIDTH], ch_b[LCD_WIDTH], result[LCD_WIDTH];
    for (uint16_t x = 0; x < LCD_WIDTH; x++) {
        uint8_t idx = (uint8_t)((x * 4 + frame) & 0x3F);
        ch_a[x] = (int16_t)(sin_lut_m[idx] * 40);
        uint8_t phase = (uint8_t)((x * 4 + frame) & 0x3F);
        ch_b[x] = (int16_t)(phase < 32 ? -2500 : 2500);
    }

    math_config_t cfg;
    cfg.operation = (math_op_t)math_op;
    cfg.scale = 1.0f;
    math_channel_compute(ch_a, ch_b, result, LCD_WIDTH, &cfg);

    uint16_t y_center = SCOPE_MID_Y;
    for (uint16_t x = 0; x < LCD_WIDTH; x++) {
        int16_t y = (int16_t)(y_center - result[x] / 100);
        if (y >= SCOPE_TOP && y < SCOPE_BOT)
            lcd_set_pixel(x, (uint16_t)y, th->warning);
    }

    const char *name = math_channel_name((math_op_t)math_op);
    font_draw_string(130, SCOPE_TOP, "MATH:", th->warning, th->warning, &font_small);
    font_draw_string(170, SCOPE_TOP, name, th->warning, th->warning, &font_small);
}

/* ═══════════════════════════════════════════════════════════════════
 * Main scope screen compositor
 * ═══════════════════════════════════════════════════════════════════ */

/* ═══════════════════════════════════════════════════════════════════
 * SPI3 Debug Overlay
 * Shows raw acquisition status for diagnosing scope data pipeline.
 * Off by default. Enable with -DSCOPE_DEBUG_OVERLAY at build time.
 * ═══════════════════════════════════════════════════════════════════ */

#ifdef SCOPE_DEBUG_OVERLAY

/* SCOPE_DBG_Y is defined with the layout constants at the top of this file,
 * because the badge rows must be positioned relative to it. */
#define SCOPE_DBG_H   58

/*
 * GPIO pin scanner — REMOVED 2026-08-13.
 *
 * It accumulated per-port "this pin has toggled since boot" masks
 * (gpio_toggle_a..e) every frame, and NOTHING read them: the overlay line
 * that printed them was replaced during the config-entry experiments, and
 * the two derived counters (pb3/pb4_toggle_count) were assigned and never
 * used, which is why they showed up as unused statics in the build. An
 * instrument with no readout is not an instrument; this file has enough
 * history of numbers that could not mean what they appeared to mean.
 *
 * It is in git if it is ever wanted again: `git log -S gpio_toggle_a --
 * firmware/src/ui/scope_ui.c` (added in 5b7437a, last read before 134fa83).
 * Note the in-context MISO finder it once carried was already deleted in
 * 2026-04-06 because it drove SPI3 from the display task and corrupted the
 * acquisition task's transfers.
 */

/* Set by draw_scope_screen (whose full-area clear wipes 180-224) so the strip
 * background is refilled exactly when needed; the live incremental path never
 * dirties it, so per-frame text updates go straight over their own opaque
 * cells with no blank state — that blank-then-text sequence at frame rate was
 * half of the visible full-screen flashing. */
static uint8_t scope_dbg_strip_dirty = 1;

/* Pad to a fixed width so opaque redraw erases a previously-longer line
 * (counters shrink after a reset; P0 flips H/L width-stable but SS does not). */
static void dbg_pad(char *s, unsigned cap, unsigned width)
{
    unsigned l = 0;
    while (s[l] != '\0') l++;
    while (l < width && l + 1 < cap) s[l++] = ' ';
    s[l] = '\0';
}

static void draw_scope_debug(const theme_t *th)
{
    /* Dark background strip */
#if (defined(FPGA_PIN_SWEEP_BUILD) && FPGA_PIN_SWEEP_BUILD) || \
    (defined(FPGA_CFG_TRACE_BUILD) && FPGA_CFG_TRACE_BUILD) || \
    (defined(FPGA_IDCODE_PROBE) && FPGA_IDCODE_PROBE)
    /* Variant overlays draw variable-length content — keep the full refill. */
    lcd_fill_rect(0, SCOPE_DBG_Y, LCD_WIDTH, SCOPE_DBG_H, 0x0000);
#else
    if (scope_dbg_strip_dirty) {
        lcd_fill_rect(0, SCOPE_DBG_Y, LCD_WIDTH, SCOPE_DBG_H, 0x0000);
        scope_dbg_strip_dirty = 0;
    }
#endif

    char buf[64];

#if defined(FPGA_PIN_SWEEP_BUILD) && FPGA_PIN_SWEEP_BUILD
    /* ── RECONFIG_N pin sweep results ───────────────────────────────────────
     * Press SAVE in scope mode to run it. Read HIT first: it is the only line
     * that can say "we found something".
     *   HIT:-- H:0 AF:0  -> every candidate pulsed, nothing moved the STATUS
     *                       register. No MCU-owned pin stock drives is RECONFIG_N.
     *   HIT:PCn          -> that pin changed the status after CONFIG_ENABLE.
     *   AF non-zero      -> that many candidates failed the IDCODE anchor and
     *                       were DISCARDED, not counted as hits. Worth a look
     *                       anyway: a pin that CLOSES the config port would also
     *                       land here (Exp L behaviour). */
    {
        const char *st = (fpga.sweep_state == 0) ? "IDLE" :
                         (fpga.sweep_state == 1) ? "RUN"  : "DONE";
        snprintf(buf, sizeof(buf), "SWEEP:%s %u/%u", st,
                 (unsigned)fpga.sweep_tested, (unsigned)fpga.sweep_total);
        font_draw_string(2, SCOPE_DBG_Y + 2, buf, 0x07E0, 0x0000, &font_small);

        snprintf(buf, sizeof(buf), "BASE:%08lX",
                 (unsigned long)fpga.sweep_baseline);
        font_draw_string(2, SCOPE_DBG_Y + 15, buf, 0x07FF, 0x0000, &font_small);

        /* PH distinguishes two very different findings, which Exp O's single
         * snapshot could not tell apart:
         *   P = the PULSE ALONE moved the status — the pin triggered something
         *       on its own, which is what a real RECONFIG_N does (reload from NV).
         *   C = the status only moved after CONFIG_ENABLE — the pulse made 0x15
         *       land, i.e. it unlocked config entry. This is the jackpot. */
        const char *ph = (fpga.sweep_hit_phase == 1) ? "P" :
                         (fpga.sweep_hit_phase == 2) ? "C" : "-";
        snprintf(buf, sizeof(buf), "HIT:%s/%s %08lX",
                 fpga_sweep_pin_name(fpga.sweep_first_hit), ph,
                 (unsigned long)fpga.sweep_hit_status);
        font_draw_string(2, SCOPE_DBG_Y + 28, buf, 0xFFE0, 0x0000, &font_small);

        snprintf(buf, sizeof(buf), "H:%u AF:%u  press SAVE",
                 (unsigned)fpga.sweep_hits, (unsigned)fpga.sweep_anchor_fail);
        font_draw_string(2, SCOPE_DBG_Y + 41, buf, 0xF81F, 0x0000, &font_small);
    }
    return;
#endif

#if defined(FPGA_CFG_TRACE_BUILD) && FPGA_CFG_TRACE_BUILD
    /* ── Step-resolved anchored status trace ────────────────────────────────
     * Six checkpoints through the config sequence, each anchored on the IDCODE.
     * Checked in this order before drawing any conclusion:
     *
     *   A: line     the anchor at each checkpoint. '0' = IDCODE found aligned,
     *               'x' = anchor FAILED and that Tn is NOT a measurement. An 'x'
     *               appearing partway through is itself the finding: the config
     *               port closed at that step (Exp L behaviour).
     *   T0..T5      anchor-corrected STATUS. FFFFFFFF means "not measured".
     *
     * All six identical => the part ignores every config command while still
     * answering reads. Any step where it MOVES is where the sequence first has
     * an effect, and is where to aim next. */
    {
        snprintf(buf, sizeof(buf), "T0:%08lX T1:%08lX",
                 (unsigned long)fpga.cfg_trace[0], (unsigned long)fpga.cfg_trace[1]);
        font_draw_string(2, SCOPE_DBG_Y + 2, buf, 0x07E0, 0x0000, &font_small);

        snprintf(buf, sizeof(buf), "T2:%08lX T3:%08lX",
                 (unsigned long)fpga.cfg_trace[2], (unsigned long)fpga.cfg_trace[3]);
        font_draw_string(2, SCOPE_DBG_Y + 15, buf, 0x07FF, 0x0000, &font_small);

        snprintf(buf, sizeof(buf), "T4:%08lX T5:%08lX",
                 (unsigned long)fpga.cfg_trace[4], (unsigned long)fpga.cfg_trace[5]);
        font_draw_string(2, SCOPE_DBG_Y + 28, buf, 0xFFE0, 0x0000, &font_small);

        char a[FPGA_CFG_TRACE_N + 1];
        for (unsigned i = 0; i < FPGA_CFG_TRACE_N; i++) {
            int8_t o = fpga.cfg_trace_anchor[i];
            a[i] = (o < 0) ? 'x' : (char)('0' + (o % 10));
        }
        a[FPGA_CFG_TRACE_N] = '\0';
        /* MV = the count of checkpoints whose status differs from T0. 0 means the
         * register never moved anywhere in the sequence. */
        unsigned moved = 0;
        for (unsigned i = 1; i < FPGA_CFG_TRACE_N; i++)
            if (fpga.cfg_trace[i] != fpga.cfg_trace[0]) moved++;
        snprintf(buf, sizeof(buf), "A:%s MV:%u H2:%c", a, moved,
                 fpga.h2_upload_done ? 'Y' : 'N');
        font_draw_string(2, SCOPE_DBG_Y + 41, buf, 0xF81F, 0x0000, &font_small);
    }
    return;
#endif

#if defined(FPGA_IDCODE_PROBE) && FPGA_IDCODE_PROBE
    /* ── Experiment J overlay: the anchored opcode-discrimination probe ──────
     * Replaces the normal overlay entirely for this build. Four opcodes read at
     * /256 on a pristine bus before the prelude, 8 bytes each.
     *
     * READ IT LIKE THIS:
     *   ID / NP identical, and each showing a repeated 4-byte group
     *     => the FPGA free-runs a fixed pattern and ignores MOSI. Confirms the
     *        2026-06-13 conclusion on a valid measurement for the first time;
     *        SSPI cannot reach the config engine and JTAG is the route.
     *   ID differs from NP, ID@ >= 0
     *     => the FPGA DOES decode SSPI opcodes. The "not in config-receive mode"
     *        conclusion collapses and the config-entry search reopens.
     *   ID@ >= 0 but not 0
     *     => IDCODE present but phase-shifted by that many bits; the reply is
     *        real and our sampling alignment is off (see Exp I).
     */
    {
        const volatile uint8_t *p;

        p = fpga.probe_idcode;
        snprintf(buf, sizeof(buf), "ID:%02X%02X%02X%02X %02X%02X%02X%02X",
                 p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]);
        font_draw_string(2, SCOPE_DBG_Y + 2, buf, 0x07E0, 0x0000, &font_small);

        p = fpga.probe_noop;
        snprintf(buf, sizeof(buf), "NP:%02X%02X%02X%02X %02X%02X%02X%02X",
                 p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]);
        font_draw_string(2, SCOPE_DBG_Y + 15, buf, 0x07FF, 0x0000, &font_small);

        snprintf(buf, sizeof(buf), "ST:%02X%02X%02X%02X US:%02X%02X%02X%02X",
                 fpga.probe_status[0], fpga.probe_status[1],
                 fpga.probe_status[2], fpga.probe_status[3],
                 fpga.probe_user[0], fpga.probe_user[1],
                 fpga.probe_user[2], fpga.probe_user[3]);
        font_draw_string(2, SCOPE_DBG_Y + 28, buf, 0xFFE0, 0x0000, &font_small);

        /* ID@ = bit offset where 0x0120681B was found, -1 = absent.
         * SM  = 0x11 and 0x00 returned identical bytes (Y => no opcode decode).
         * RP  = the 0x11 reply repeats every 4 bytes (Y => free-running pattern).
         * PO@ = same IDCODE search on the 0x11 read taken AFTER CONFIG_ENABLE.
         * CL@ = same again AFTER the full upload and the 0x3A close. Per Exp L a
         *       configured part stops answering 0x11, so CL@ >= 0 means the config
         *       port never closed => we are definitively NOT configured. */
        snprintf(buf, sizeof(buf), "ID@%d SM:%c RP:%c PO@%d CL@%d",
                 (int)fpga.probe_id_bit,
                 fpga.probe_all_same ? 'Y' : 'N',
                 fpga.probe_repeats  ? 'Y' : 'N',
                 (int)fpga.probe_id_bit_post,
                 (int)fpga.probe_id_bit_close);
        font_draw_string(2, SCOPE_DBG_Y + 41, buf, 0xF81F, 0x0000, &font_small);
    }
    return;
#endif

    /* Line 1 (green): transport counters from the real FPGA path */
    /* Line 1 (green): post-upload scope-engine config readback.
     * SS = fpga.scope_status[] from the 0x03 status read — stock capture
     * returns 00 01 42 2E. CL = 0x3A close status — stock returns F8.
     * R  = first 4 raw CH1 bytes (pre-cal), to see if samples vary at all. */
    snprintf(buf, sizeof(buf), "SS:%02X%02X%02X%02X CL:%02X R:%02X%02X%02X%02X",
             fpga.scope_status[0], fpga.scope_status[1],
             fpga.scope_status[2], fpga.scope_status[3],
             fpga.h2_close_status,
             fpga.diag_ch1_raw[0], fpga.diag_ch1_raw[1],
             fpga.diag_ch1_raw[2], fpga.diag_ch1_raw[3]);
    dbg_pad(buf, sizeof(buf), 38);
    font_draw_string(2, SCOPE_DBG_Y + 2, buf,
                     0x07E0, 0x0000, &font_small);  /* green */

    /* Line 2 (cyan): acquisition state and critical control pins */
    snprintf(buf, sizeof(buf), "OK:%u TO:%u 1:%02X P0:%c P6:%c B:%c",
             (unsigned)fpga.spi3_ok_count,
             (unsigned)fpga.spi3_total_timeouts,
             fpga.spi3_first_byte,
             (GPIOC->idt & (1 << 0)) ? 'H' : 'L',
             (GPIOC->odt & (1 << 6)) ? 'H' : 'L',
             (GPIOB->odt & (1 << 11)) ? 'H' : 'L');
    dbg_pad(buf, sizeof(buf), 38);
    font_draw_string(2, SCOPE_DBG_Y + 15, buf,
                     0x07FF, 0x0000, &font_small);  /* cyan */

    /* Line 3 (yellow): Init handshake responses + raw PB4 state
     * G1[0-3] = sync+0x05+pad, G2[4-6] = 0x12+pad, G3[7-10] = 0x15+pad+0x3B
     * PB4: raw GPIO read of the MISO pin (1=HIGH/floating, 0=driven LOW) */
    /* L/H = min/max across the whole CH1 acquisition buffer. If L==H the
     * samples are a stuck constant (analog/trigger problem); if they spread,
     * real signal is arriving and the fault is downstream in rendering. */
    {
        const volatile uint8_t *cb = view_ch1();
        uint8_t lo = 0xFF, hi = 0x00;
        for (uint32_t i = 0; i < FPGA_ADC_BUF_SIZE; i++) {
            uint8_t v = cb[i];
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
        /* CFG = Gowin STATUS_REGISTER (opcode 0x41) read right after the 0x3A
         * close — the authoritative "did the upload take?" verdict. Read at a
         * forced /256 since 2026-07-28; every earlier value was clocked at /2
         * and slipped one bit (the persistent 80 01 C8 10 is 0x00039020 read
         * one bit early — see fpga.c [6b]).
         *
         * D = DONE_FINAL (bit 13) — 1 means configuration completed. This, not
         *     SYSTEM_EDIT_MODE, is the success signal (Exp H showed stock reads
         *     the same 0x00039020 at the config-enable instant that we do, so
         *     ED cannot discriminate).
         * E = the error nibble, bits 3..0 = TIMEOUT | ID_VERIFY_FAILED |
         *     BAD_COMMAND | CRC_ERROR. Non-zero means bytes DID reach the config
         *     engine and were rejected → a content/transport bug, localizable.
         *     Zero with D=0 means the engine never received anything at all. */
        uint32_t sr = ((uint32_t)fpga.cfg_status_reg[0] << 24) |
                      ((uint32_t)fpga.cfg_status_reg[1] << 16) |
                      ((uint32_t)fpga.cfg_status_reg[2] << 8)  |
                      ((uint32_t)fpga.cfg_status_reg[3]);
        /* A = the post-0x3A IDCODE anchor: the bit offset at which 0x0120681B was
         *     found in the read taken immediately before CFG, at the same clock.
         *     A>=0  -> CFG was read on a validated path AND the config port is
         *             still open, i.e. we are definitively NOT configured.
         *     A=-1  -> either the port closed (Exp L: what a successfully
         *             configured part does) or the bus is dead. CFG is then
         *             UNTRUSTWORTHY on its own — corroborate with a live trace. */
        snprintf(buf, sizeof(buf), "CFG:%08lX D%u E%X A%d L%u H%u",
                 (unsigned long)sr,
                 (unsigned)((sr >> 13) & 1u),
                 (unsigned)(sr & 0x0Fu),
                 (int)fpga.probe_id_bit_close,
                 (unsigned)lo, (unsigned)hi);
    }
    dbg_pad(buf, sizeof(buf), 38);
    font_draw_string(2, SCOPE_DBG_Y + 28, buf,
                     0xFFE0, 0x0000, &font_small);  /* yellow */

    /* Line 4 (magenta): SPI3 CTRL1 + the EDIT_MODE probe + H2 upload flag.
     * S1 = SPI3 CTRL1 as latched during the config frame. Bits[5:3] are BR, so
     *      0347 = /2 (stock, Exp F fidelity build) and 037F = /256. This is the
     *      on-device proof of which clock the config frame actually ran at.
     * ED = STATUS_REGISTER (0x41) read at /256 immediately after 0x15.
     *      SYSTEM_EDIT_MODE is bit 7 of the ASSEMBLED 32-bit word, i.e. bit 7 of
     *      ED[3] — NOT bit 7 of ED[0], as this comment and scripts/swd_fpga_status.sh
     *      both said until 2026-07-28. (Same verdict either way for 0x00039020:
     *      ED[3]=0x20, bit 7 clear. But the test was reading bit 31.)
     *      Exp H demoted this from "the wall" to a non-discriminator: stock reads
     *      the same 0x00039020 here and still configures. Compare CFG's D flag.
     * Dropped S2/ST here — CTRL2 and STS were static (0003 / 0002) across every
     * run so far, and ED is the number this experiment turns on.
     * H2T means bytes streamed, not recovered FPGA acceptance. */
    snprintf(buf, sizeof(buf), "S1:%04X ED:%02X%02X%02X%02X H2T:%c",
             (uint16_t)fpga.diag_spi_ctrl1,
             fpga.edit_mode_status[0], fpga.edit_mode_status[1],
             fpga.edit_mode_status[2], fpga.edit_mode_status[3],
             fpga.h2_upload_done ? 'Y' : 'N');
    dbg_pad(buf, sizeof(buf), 38);
    font_draw_string(2, SCOPE_DBG_Y + 41, buf,
                     0xF81F, 0x0000, &font_small);  /* magenta */
}

#endif /* SCOPE_DEBUG_OVERLAY */

/* ═══════════════════════════════════════════════════════════════════
 * X-Y (Lissajous) view — CH1 drives X, CH2 drives Y
 *
 * Plots the two ADC buffers against each other instead of against time:
 * op04 (CH1) -> horizontal, op05 (CH2) -> vertical. The buffers come from
 * one synchronised acquisition and were bench-confirmed time-aligned
 * (~20 deg phase spread, EXP-21 2026-08-21), so (ch1[i], ch2[i]) is a
 * single instant and a Lissajous figure renders coherently.
 *
 * CH2's readout is a dead buffer until its vertical-offset reference
 * (TMR13 CH1 PWM-DAC on PA6) is armed — the same thing `trig2 raw` does
 * from the shell — so this view arms it once on first entry. Square plot
 * area (side = SCOPE_H) so frequency ratios are not distorted.
 *
 * Reads the volatile buffers directly (no tear-check copy): a frame the
 * acq task is mid-updating just displaces a few points, cosmetically
 * negligible here. Consecutive samples are connected so the locus reads as
 * a continuous trace, the way an analog scope draws X-Y.
 * ═══════════════════════════════════════════════════════════════════ */

/* Bresenham segment written into the persistence buffer (buffer coords). */
static void xy_line_persist(int x0, int y0, int x1, int y1)
{
    int dx = x1 - x0, dy = y1 - y0;
    int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    int err = (dx > dy ? dx : -dy) / 2, e2;
    for (;;) {
        persist_add_point((uint16_t)x0, (uint16_t)y0);
        if (x0 == x1 && y0 == y1) break;
        e2 = err;
        if (e2 > -dx) { err -= dy; x0 += sx; }
        if (e2 <  dy) { err += dx; y0 += sy; }
    }
}

/* The X-Y view borrows the two vertical-offset references for its centring
 * servo below. Until 2026-11-27 it set both to 2048 on its first visit and
 * left them wherever its servo got them on the way out: on s00500's unit
 * DAC1 2048 -> 2723 and TMR13 2114 -> 2623 after one visit (that build armed
 * TMR13 at 2114; main arms 2544), moving each channel's 0 V by 60-80 counts
 * in the time view until a reboot. Now the display task notes
 * every scope frame's view (scope_xy_note_view, from main.c's scope_render):
 * entering X-Y saves the codes in force and starts the servo from them,
 * leaving restores them. The display task also calls it with false when the
 * mode key leaves the scope, since scope_view survives the mode change. The
 * servo runs in the same task, so nothing races the restore. A code of 0
 * (never armed: the emulator) is not restored.
 *
 * A `fpga scope center` or `trig raw` / `trig2 raw` done while in X-Y is
 * overwritten by the restore on exit. That is deliberate: the servo fights
 * those codes while X-Y is up, and the codes worth keeping are the ones the
 * time view had. */
static bool     xy_on;          /* the last scope frame was X-Y */
static bool     xy_reseed;      /* entered: start the servo from the saved codes */
static uint16_t xy_saved1, xy_saved2;
#ifdef CH1_STREAM
static bool xy_factory1, xy_factory2;
#endif

void scope_xy_note_view(bool xy)
{
    if (xy && !xy_on) {
        xy_saved1 = scope_trigger_dac_last();
        xy_saved2 = scope_trigger_ch2_last();
#ifdef CH1_STREAM
        xy_factory1 = fpga_factory_zero_q8(0) != 0;
        xy_factory2 = fpga_factory_zero_q8(1) != 0;
#endif
        xy_reseed = true;
    } else if (!xy && xy_on) {
#ifdef CH1_STREAM
        /* The range or bank can change during X-Y. Restore the current
         * midpoint on calibrated inputs, preserving manual overrides. */
        if (xy_factory1) xy_saved1 = fpga_factory_zero_code(0);
        if (xy_factory2) xy_saved2 = fpga_factory_zero_code(1);
#endif
        if (xy_saved1 != 0u) scope_trigger_dac_raw(xy_saved1);
        if (xy_saved2 != 0u) scope_trigger_ch2_raw(xy_saved2);
    }
    xy_on = xy;
}

void draw_xy_screen(void)
{
    const theme_t *th = theme_get();
    const uint16_t side = SCOPE_H;                 /* square side, 168 or 216 px */
    const uint16_t x0   = (LCD_WIDTH - side) / 2;  /* centred: 76 */
    const uint16_t y0   = SCOPE_TOP;               /* 18 */
    const uint16_t cx   = x0 + side / 2;
    const uint16_t cy   = y0 + side / 2;

    /* On each entry: the offset DACs (CH1 DAC1 + CH2 TMR13/PA6) start from
     * the codes the time view had (saved by scope_xy_note_view, restored on
     * the way out), and the shared persistence buffer, borrowed here for the
     * phosphor trail (X-Y and the time-domain persistence overlay never run
     * at once), starts clean. */
    static int  xy_dac1 = 2048, xy_dac2 = 2048;
    static bool xy_seeded = false;               /* the auto-scale below */
    if (xy_reseed) {
        xy_reseed = false;
        xy_dac1 = xy_saved1 ? (int)xy_saved1 : 2048;
        xy_dac2 = xy_saved2 ? (int)xy_saved2 : 2048;
        scope_trigger_dac_init();
        scope_trigger_ch2_init();
        scope_trigger_dac_raw((uint16_t)xy_dac1);
        scope_trigger_ch2_raw((uint16_t)xy_dac2);
        if (!persist_is_initialized()) persist_init();
        persist_set_mode(PERSIST_LOW);             /* short phosphor tail */
        persist_clear();
        xy_seeded = false;
    }

    /* Margins + title: background repaint of the strips either side of the
     * square (also wipes a prior view on entry). The square is streamed from
     * the persistence buffer below and never blanks, so there is no flash. */
    lcd_fill_rect(0, SCOPE_TOP, x0, SCOPE_H, th->background);
    lcd_fill_rect((uint16_t)(x0 + side), SCOPE_TOP,
                  (uint16_t)(LCD_WIDTH - (x0 + side)), SCOPE_H, th->background);
    font_draw_string(4, SCOPE_TOP + 2, "X-Y", th->text_secondary,
                     th->background, &font_small);

    const volatile uint8_t *xb = view_ch1();
    const volatile uint8_t *yb = view_ch2();
    bool have = view_ready() && xb != NULL && yb != NULL
                && !view_peak()      /* min against min is not X against Y */
                && persist_is_initialized();

#ifndef DISPLAY_PIPELINE
    /* Snapshot buffers live on the FreeRTOS heap, not in .bss: these 2 KB
     * put the guest-flavour links over the RAM ceiling (make guest stopped
     * linking at 352 B over on main alone, before fw_loader's buffers even
     * joined it — #29). Allocated once, on first X-Y frame with data, and
     * kept; on this heap (32 KB, ~14 KB measured free) the failure path is
     * decorative, but it fails to "no snapshot", never to a null deref. */
    static uint8_t *xy_xs, *xy_ys;
    if (have && (xy_xs == NULL || xy_ys == NULL)) {
        if (xy_xs == NULL) xy_xs = pvPortMalloc(FPGA_ADC_BUF_SIZE);
        if (xy_ys == NULL) xy_ys = pvPortMalloc(FPGA_ADC_BUF_SIZE);
        if (xy_xs == NULL || xy_ys == NULL) have = false;
    }
#endif

#ifdef DISPLAY_PIPELINE
    /* Fade X-Y by wall time instead of one decay for every LCD repaint. */
    static uint32_t faded;
    uint32_t now=xTaskGetTickCount();
    if (!faded || now-faded>1000) faded=now-50;
    if (now-faded>=50) {
        unsigned steps=(now-faded)/50;
        if (steps>16) steps=16;
        faded=now;
        if (scope_state_get()->running) while (steps--) persist_decay();
    }
    display_scope_source(screen.id);
#else
    persist_decay();
#endif

    if (have) {
#ifdef DISPLAY_PIPELINE
        const uint8_t *xs=screen.sample[0], *ys=screen.sample[1];
#else
        /* Coherent snapshot (odd generation = acq commit in progress). */
        uint8_t *const xs = xy_xs;
        uint8_t *const ys = xy_ys;
        for (int t = 0; t < 4; t++) {
            uint32_t g0 = view_gen();
            memcpy(xs, (const void *)xb, FPGA_ADC_BUF_SIZE);
            memcpy(ys, (const void *)yb, FPGA_ADC_BUF_SIZE);
            if ((g0 & 1u) == 0u && view_gen() == g0)
                break;
        }

#endif
        uint8_t xmin = 255, xmax = 0, ymin = 255, ymax = 0;
        for (uint16_t i = 0; i < FPGA_ADC_BUF_SIZE; i++) {
            if (xs[i] < xmin) xmin = xs[i];
            if (xs[i] > xmax) xmax = xs[i];
            if (ys[i] < ymin) ymin = ys[i];
            if (ys[i] > ymax) ymax = ys[i];
        }
        const int xmid_raw = (xmin + xmax) / 2;
        const int ymid_raw = (ymin + ymax) / 2;
        int rng_raw = (xmax - xmin) > (ymax - ymin) ? (xmax - xmin) : (ymax - ymin);
        if (rng_raw < 4) rng_raw = 4;

        /* Smoothed auto-scale: rounded EMA (alpha 1/8) of centre and span. */
        static int xmid = 128, ymid = 128, rng = 64;
        if (!xy_seeded) { xmid = xmid_raw; ymid = ymid_raw; rng = rng_raw; xy_seeded = true; }
        else {
            xmid += ((xmid_raw - xmid) + (xmid_raw >= xmid ? 4 : -4)) / 8;
            ymid += ((ymid_raw - ymid) + (ymid_raw >= ymid ? 4 : -4)) / 8;
            rng  += ((rng_raw  - rng ) + (rng_raw  >= rng  ? 4 : -4)) / 8;
        }
        if (rng < 4) rng = 4;

        /* Auto-centre servo on the offset DACs (baseline -> ADC mid-scale). */
        int e1 = 128 - xmid_raw, e2 = 128 - ymid_raw;
        if (e1 > 4 || e1 < -4) {
            xy_dac1 += e1 * 5;
            if (xy_dac1 < 0) xy_dac1 = 0; else if (xy_dac1 > 4095) xy_dac1 = 4095;
            scope_trigger_dac_raw((uint16_t)xy_dac1);
        }
        if (e2 > 4 || e2 < -4) {
            xy_dac2 += e2 * 5;
            if (xy_dac2 < 0) xy_dac2 = 0; else if (xy_dac2 > 4095) xy_dac2 = 4095;
            scope_trigger_ch2_raw((uint16_t)xy_dac2);
        }

        /* Plot into the persistence buffer, buffer coords (x 0..319,
         * y 0..PERSIST_HEIGHT-1 = screen y - SCOPE_TOP). Y inverted. */
        const int half  = side / 2 - 6;
        const int chord = side / 3;
        const int xl = (int)x0, xh = (int)x0 + (int)side - 1;
        const int yl = 0,       yh = (int)side - 1;
        const int cyb = (int)cy - (int)SCOPE_TOP;
        int pbx = 0, pby = 0;
        for (uint16_t i = 0; i < FPGA_ADC_BUF_SIZE; i++) {
            int bx = (int)cx + ((int)xs[i] - xmid) * half * 2 / rng;
            int by = cyb - ((int)ys[i] - ymid) * half * 2 / rng;
            if (bx < xl) bx = xl; else if (bx > xh) bx = xh;
            if (by < yl) by = yl; else if (by > yh) by = yh;
            if (i > 0) {
                int adx = bx > pbx ? bx - pbx : pbx - bx;
                int ady = by > pby ? by - pby : pby - by;
                if (adx < chord && ady < chord)
                    xy_line_persist(pbx, pby, bx, by);
                else
                    persist_add_point((uint16_t)bx, (uint16_t)by);
            } else {
                persist_add_point((uint16_t)bx, (uint16_t)by);
            }
            pbx = bx; pby = by;
        }
    }

    /* Stream the square from the persistence buffer, compositing the centre
     * axes. Empty pixels -> background, so faded points erase cleanly and the
     * square is repainted with no blank phase (no flash). */
    const uint8_t *pb = persist_get_buffer();
    uint16_t xy_row[SCOPE_PLOT_H_MAX];            /* stack, not BSS — one row of the square */
    const int cxr = (int)cx - (int)x0;      /* centre col within the square */
    const int cyr = (int)cy - (int)y0;      /* centre row within the square */
    for (int ry = 0; ry < (int)side; ry++) {
        for (int rx = 0; rx < (int)side; rx++) {
            uint8_t inten = pb ? pb[ry * PERSIST_WIDTH + (int)x0 + rx] : 0;
            uint16_t c;
            if (inten)
                c = persist_intensity_to_color_ch1(inten);
            else if (rx == cxr || ry == cyr)
                c = th->grid;
            else
                c = th->background;
            xy_row[rx] = c;
        }
        lcd_blit_rect(x0, (uint16_t)(y0 + ry), side, 1, xy_row);
    }

    if (!have)
        font_draw_string_center(LCD_WIDTH / 2, SCOPE_MID_Y, "X-Y: no signal",
                                th->warning, th->background, &font_small);
}

void draw_scope_screen(uint32_t frame)
{
    const theme_t *th = theme_get();
    const scope_state_t *ss = scope_state_get();

    /* Everything below draws in the plot; with the bar over it, the covered
     * rows are left alone so the bar never blinks. */
    lcd_clip_bottom = (uint16_t)SCOPE_VIS_BOT;

    /* Clear waveform area */
    lcd_fill_rect(0, SCOPE_TOP, LCD_WIDTH, SCOPE_H, th->background);

    /* Layer 1: Persistence overlay (under everything) */
#ifndef DISPLAY_PIPELINE
    draw_persistence_overlay(frame);
#else
    display_invalidate();
#endif

    /* Layer 2: Grid */
    draw_scope_grid();

    /* Layer 3: Trigger level indicator */
    draw_trigger_indicator(ss, th, trigger_marker_y_full(ss));

    /* Draw the ground arrows after both projections have been prepared. */
    draw_demo_waveform(frame);
    draw_ground_markers(ss, th);
#ifdef DISPLAY_PIPELINE
    if (screen.id) display_scope_source(screen.id);
    if (display_trace && screen.id && scope_view==SCOPE_VIEW_TIME)
        draw_scope_live_frame();
#endif

    /* Mask strip at the bottom of the live band (the compositor paints the
     * same rows), only when draw_demo_waveform() armed the overlay. */
    draw_mask_strip(th, LIVE_BAND_BOT);

    /* Trigger-position marker: a small down-pointing triangle at the top of
     * the scope area over the column where the trigger point actually landed
     * (not where it was asked to land -- the fallback may not honour it).
     * Off the screen, it points at the edge the trigger is beyond. */
    for (int x = 0; x < LCD_WIDTH; x++) {
        int lo, hi;
        trig_marker_rows(x, &lo, &hi);
        for (int r = lo; r < hi; r++)
            lcd_set_pixel((uint16_t)x, (uint16_t)(SCOPE_TOP + r), th->trigger);
    }

    /* Layer 6: Math channel overlay */
    draw_math_waveform(frame);

    /* Layer 7: Cursor lines */
    draw_cursors();

    /* (Layer 8, the trigger status badge, moved to the top bar with the
     * real trigger state: status_bar.c, 2026-12-16, F05/F17.) */

    /* Layer 9: Run/Stop */
    draw_run_stop(ss, th);
    lcd_clip_bottom = LCD_HEIGHT;

    /* Layer 10: Measurement strip, below or over the plot (U03) */
#ifdef DISPLAY_PIPELINE
    time_strip.count[0] = time_strip.count[1] = 0;
#endif
    draw_strip(ss, th);

    /* Layer 11: Quick-change popup (on top of everything) */
    draw_popup(th);

    /* The active channel ("CH1" top-left) is underlined in the top bar since
     * the softkey UI, and the SPI3 counter is a bench readout (U02): debug
     * builds only. Both sat inside the live band, where the next live frame
     * painted over them (F17). */
#if !defined(EMULATOR_BUILD) && defined(SCOPE_DEBUG_OVERLAY)
    /* SPI3 acquisition diagnostic — small text overlay top-center.
     * Shows probing status so we can see FPGA data flow without serial. */
    {
        char spi3_buf[24];
        uint16_t spi3_color;
        if (fpga.spi3_ok_count > 0) {
            snprintf(spi3_buf, sizeof(spi3_buf), "SPI3:OK %u",
                     (unsigned)fpga.spi3_ok_count);
            spi3_color = th->success;
        } else if (fpga.spi3_total_timeouts > 0) {
            snprintf(spi3_buf, sizeof(spi3_buf), "SPI3:-- %u [%02X]",
                     (unsigned)fpga.spi3_total_timeouts,
                     fpga.spi3_first_byte);
            spi3_color = th->warning;
        } else if (fpga.initialized) {
            snprintf(spi3_buf, sizeof(spi3_buf), "SPI3:wait");
            spi3_color = th->text_secondary;
        } else {
            snprintf(spi3_buf, sizeof(spi3_buf), "SPI3:off");
            spi3_color = th->text_secondary;
        }
        font_draw_string(40, SCOPE_TOP + 2, spi3_buf,
                         spi3_color, th->background, &font_small);
    }
#endif

#ifdef SCOPE_DEBUG_OVERLAY
    /* Layer 12: SPI3 debug overlay (bottom of screen) */
    scope_dbg_strip_dirty = 1;   /* the :1050-style full clear wiped 180-224 */
    draw_scope_debug(th);
#endif
}

/* ═══════════════════════════════════════════════════════════════════
 * Live incremental frame (2026-08-12 rendering pass)
 *
 * Flicker-free trace update for the real-data path: repaints the waveform
 * band column-by-column, compositing each pixel's FINAL color (trace over
 * trigger line over crosshair over grid over background) into one streamed
 * window write per column — the screen never holds a blank state, unlike
 * draw_scope_screen's clear-then-redraw, which is the visible flash. Grid
 * pixels are re-plotted arithmetically (there is no framebuffer to restore
 * from; pattern mirrors draw_scope_grid exactly). Cost: one lcd_set_window
 * (~13 us) per column + streamed pixel writes ≈ 6-8 ms per frame — 20 fps
 * capable, vs the full path's blank-flash at any rate.
 *
 * Decorations (badges, ground markers, cursors, popups, trigger arrow) are
 * NOT drawn here. main.c falls back to draw_scope_screen whenever a popup
 * is active or cursors are on, and button DCMDs still force full redraws,
 * so those layers refresh exactly when they can change.
 * ═══════════════════════════════════════════════════════════════════ */
/* One column of the live band, composed before it is sent (EXP-97). */
#ifdef DISPLAY_PIPELINE
/* The shared trace owner is distinct from X-Y persistence. It is acquired
 * only on entry into the time view, never from a producer or interrupt. */
typedef union {
    envelope_t env[2];
    trace_history_t map;
} trace_pool_t;
_Static_assert(sizeof(trace_pool_t)==SHMEM_NEED_TRACE,"trace accounting drift");
_Static_assert(sizeof(trace_pool_t)<=SHMEM_POOL_SIZE,"trace scratch overflow");
static volatile unsigned write_bank;
static volatile uint8_t history_mode;
static uint32_t last_fade;
static bool fade_paused;
void display_history_pause(void)
{
    if (history_mode==TRACE_PERSIST && !scope_state_get()->running)
        fade_paused=true;
}
static trace_map_t projection[2];
static uint32_t history_key;
static bool previous_valid;
static uint8_t previous[DISPLAY_W][4];
static int16_t prev_trigger, prev_anchor;
static bool prev_hole;
static uint16_t prev_bottom;
static uint8_t prev_style;
static const envelope_t *shown_env;
static const trace_history_t *shown_map;

void display_invalidate(void)
{
    previous_valid=false;
    time_strip.count[0] = time_strip.count[1] = 0;
}
void display_history_reset(void)
{
    history_mode=TRACE_NORMAL;
    shown_env=NULL;
    shown_map=NULL;
    display_invalidate();
    if (shared_mem_get(SHMEM_OWNER_TRACE)) shared_mem_release();
}

static uint32_t trace_key(const scope_state_t *ss)
{
    uint32_t h=ss->timebase_idx | ((uint32_t)ss->ch1.vdiv_idx<<8) |
        ((uint32_t)ss->ch2.vdiv_idx<<16) | ((uint32_t)ss->ch1.enabled<<24) |
        ((uint32_t)ss->ch2.enabled<<25) | (ss->graticule<<26) | (ss->soft_trigger<<29);
    h=h*31u+ss->trigger.source*8u+ss->trigger.edge;
    h=h*31u+ss->ch1.coupling*8u+ss->ch2.coupling;
    h=h*31u+(uint32_t)ss->trigger.level;
    h=h*31u+ss->trigger.fine;
    h=h*31u+(uint32_t)scope_trig_x();
    h=h*31u+(uint16_t)pan_x;
    h=h*31u+(uint16_t)pan_y[0];
    h=h*31u+(uint16_t)pan_y[1];
    return h*257u+SCOPE_H;
}

/* Called in the SPI producer after successful paired publication. Only
 * accumulate into the active bank. No wait for the LCD or transfer task. */
void display_history_capture(void)
{
    uint8_t mode=history_mode;
    if (!mode || mode!=display_trace || current_mode!=MODE_OSCILLOSCOPE ||
        scope_view!=SCOPE_VIEW_TIME) return;
    trace_pool_t *pool=(void *)shared_mem_get(SHMEM_OWNER_TRACE);
    const scope_state_t *ss=scope_state_get();
    if (!pool || history_key!=trace_key(ss)) return;
    uint32_t start=DWT->CYCCNT;
    unsigned bank=write_bank;
    alignment_t alignment;
    uint16_t off=trace_offset(ss,ss->trigger.source==TRIG_SRC_CH2 ?
        fpga_get_ch2_buf():fpga_get_ch1_buf(),fpga_acq_record_time_ordered(),
        fpga_acq_trig_source_get(),&alignment,false);
    for (unsigned ch=0;ch<2;ch++) {
        if (!projection[ch].on) continue;
        const volatile uint8_t *b=(ch?fpga_get_ch2_buf():fpga_get_ch1_buf())+off;
        const volatile int8_t *f=fpga_acq_frac(b);
        for (unsigned x=0;x<DISPLAY_W;x++) {
            int v=avg_fine(b,f,x);
            if (mode==TRACE_ENVELOPE) {
                envelope_add(&pool->env[bank],ch,x,v,v);
            } else {
                int row=trace_y_fine(&projection[ch],v)-SCOPE_TOP;
                history_hit(&pool->map,bank,ch,x,(unsigned)row);
            }
        }
    }
    if (mode==TRACE_ENVELOPE) pool->env[bank].valid=true;
    ++display_stats.combined;
    uint32_t cycles=DWT->CYCCNT-start;
    display_stats.history_cycles=cycles;
    if (cycles>display_stats.history_max) display_stats.history_max=cycles;
}

static void trace_present(const scope_state_t *ss,trace_map_t *a,trace_map_t *b)
{
    unsigned mode=display_trace;
    shown_map=NULL;
    shown_env=NULL;
    if (!mode) {
        if (history_mode) display_history_reset();
        return;
    }
    uint32_t key=trace_key(ss);
    trace_pool_t *pool=(void *)shared_mem_get(SHMEM_OWNER_TRACE);
    uint32_t now=xTaskGetTickCount();
    if (!pool || mode!=history_mode || history_key!=key) {
        display_history_reset();
        pool=(void *)shared_mem_acquire(SHMEM_OWNER_TRACE);
        if (!pool) return;
        history_key=key;
        write_bank=0;
        projection[0]=*a;
        projection[1]=*b;
        last_fade=now;
        __DMB();
        history_mode=mode;
    }
    if (!ss->running || fade_paused) last_fade=now;
    fade_paused=!ss->running;
    unsigned bank=write_bank;
    if (mode==TRACE_ENVELOPE) {
        if (pool->env[bank].valid) {
            pool->env[bank^1].valid=false;
            __DMB();
            write_bank=bank^1;
        }
        if (pool->env[write_bank^1].valid) shown_env=&pool->env[write_bank^1];
    } else {
        /* Freeze the projection for a history epoch. Re-autoscaling each
         * record would draw a previously flat DC input at a false voltage. */
        const volatile int8_t *fa=a->fr,*fb=b->fr;
        *a=projection[0]; *b=projection[1];
        a->fr=fa; b->fr=fb;
        write_bank=bank^1;
        __DMB();
        uint32_t steps=(now-last_fade)/120u;
        last_fade+=steps*120u;
        uint32_t start=DWT->CYCCNT;
        history_apply(&pool->map,bank,steps);
        uint32_t elapsed=DWT->CYCCNT-start;
        if (elapsed>display_stats.merge_max) display_stats.merge_max=elapsed;
        shown_map=&pool->map;
    }
}

static uint16_t trace_trail(unsigned x,unsigned row,uint16_t bg,uint16_t c1,uint16_t c2)
{
    if (!shown_map || row>=TRACE_H) return bg;
    const uint8_t *column=shown_map->fade+x*(TRACE_H/2);
    unsigned pair=(column[row>>1]>>(4*(row&1)))&15;
    if (!pair && display_quality && row>0) {
        --row;
        pair=(column[row>>1]>>(4*(row&1)+1))&5;
    }
    if (!pair) return bg;
    unsigned v=pair&3;
    return font_blend(bg,v?c1:c2,(v?v:pair>>2)*4u);
}
#endif

static uint16_t render_line[LCD_WIDTH];
#define live_col render_line

void draw_scope_live_frame(void)
{
    const theme_t *th = theme_get();
    const scope_state_t *ss = scope_state_get();
    const volatile uint8_t *b1 = view_ch1();
    const volatile uint8_t *b2 = view_ch2();

    if (!b1 || !b2) return;

    /* Software trigger — THIS is the per-frame live path, so this is where the
     * free-run "dancing" actually happens. Shift both channels' render window
     * to the trigger source's crossing, using the same helper and offset as the
     * full path (draw_demo_waveform) so the two renderers stay in phase. Both
     * channels shift by the same amount to stay time-aligned. */
    {
        const volatile uint8_t *trig_src =
            display_source_ch2(ss) ? b2 : b1;
        uint16_t toff = scope_soft_trigger_offset(ss, trig_src);
        b1 += toff;
        b2 += toff;
    }
    mask_overlay_begin();          /* per-column mask colours, see draw_mask_strip */

    /* The live band stops where fixed furniture begins (LIVE_BAND_BOT): the
     * plot's bottom edge, or the debug lines in overlay builds. Until
     * 2026-12-16 the measurement badges sat inside the plot and the band had
     * to stop above them -- two occlusion bugs in a row came from getting
     * that wrong (2026-08-14). The strip below the plot removes the case. */
    const uint16_t band_bot = LIVE_BAND_BOT;
    /* Read once: a runtime geometry in the pixel loop costs a load and a
     * divide for every pixel (the height was a constant until 2026-12-18). */
    const uint16_t mid_y   = (uint16_t)SCOPE_MID_Y;
    const uint16_t grid_px = (uint16_t)SCOPE_GRID_PX;

    /* Project exactly as the full path does, including its band split, so a
     * change of renderer never moves the trace. The transform runs against
     * SCOPE_BOT even though this function only PAINTS down to band_bot: the
     * full path draws the trace over that strip and then paints the badges on
     * top, so matching its geometry means matching its y_bot, not its visible
     * extent.
     *
     * trace_map_prep applies the same per-channel pan in both paths. */
    const bool en1 = ss->ch1.enabled;
    const bool en2 = ss->ch2.enabled;

    trace_map_t a1 = {0};
    trace_map_t a2 = {0};
    if (en1 && en2) {
        trace_map_prep(&a1, b1, SCOPE_TOP, SCOPE_MID_Y - 1, 0);
        trace_map_prep(&a2, b2, SCOPE_MID_Y + 1, SCOPE_BOT, 1);
    } else if (en1) {
        trace_map_prep(&a1, b1, SCOPE_TOP, SCOPE_BOT, 0);
    } else if (en2) {
        trace_map_prep(&a2, b2, SCOPE_TOP, SCOPE_BOT, 1);
    }

#ifdef DISPLAY_PIPELINE
    if (!screen.id) { display_invalidate(); return; }
    display_scope_source(screen.id);
    trace_present(ss,&a1,&a2);
    /* Persistence can restore its original projection. */
    if (en1 && en2 && ss->graticule == GRATICULE_TRUE) {
        ground_shift[0] = a1.origin_y - (SCOPE_TOP + SCOPE_MID_Y - 1) / 2 - pan_y[0];
        ground_shift[1] = a2.origin_y - (SCOPE_MID_Y + 1 + SCOPE_BOT) / 2 - pan_y[1];
    }
#endif

    /* Trigger dotted line, placed exactly as the full path places it: on the
     * trigger source's projection, at the record code where the hardware fires. */
    int16_t trig_y = trigger_marker_y(ss, display_source_ch2(ss) ? &a2 : &a1);
    if (trig_y < SCOPE_TOP + 2) trig_y = SCOPE_TOP + 2;
    if (trig_y > SCOPE_BOT - 3) trig_y = SCOPE_BOT - 3;
    const uint16_t trig_step = scope_trig_level_focus ? 1u : 3u;   /* dot mask */

    int16_t p1 = 0, p2 = 0;  /* previous column's y — vertical continuity */

    /* Popup hole, clamped into the band so a future move of either rectangle
     * cannot produce an inverted or out-of-band window. */
    bool     hole     = (popup_frames > 0);
    uint16_t hole_top = POPUP_Y;
    uint16_t hole_bot = POPUP_Y + POPUP_H;
    if (hole_top < SCOPE_TOP) hole_top = SCOPE_TOP;
    if (hole_bot > band_bot)  hole_bot = band_bot;
    if (hole_top >= hole_bot) hole = false;
    const int16_t g1 = ground_row(0, en2), g2 = ground_row(1, en1);
#ifdef DISPLAY_PIPELINE
    const uint8_t style=(en1?1:0)|(en2?2:0)|(trig_step<<2)|(g_mask_ov_on?16:0)|(display_quality?32:0);
    const int16_t anchor=g_trig_x_actual+g_trig_side*512;
    static int16_t old_ground[2];
    bool same_ground = old_ground[0] == g1 && old_ground[1] == g2;
    old_ground[0] = g1;
    old_ground[1] = g2;
    const bool patch=same_ground && previous_valid && !g_mask_ov_on && !g_mask_bounds_on &&
        prev_style==style && prev_hole==hole && prev_bottom==band_bot &&
        prev_trigger==trig_y && prev_anchor==anchor;
    previous_valid=false;
    prev_style=style;
    prev_bottom=band_bot;
    prev_trigger=trig_y;
    prev_anchor=anchor;
    prev_hole=hole;
    const bool reverse=display_reverse;
    for (uint16_t col=0;col<LCD_WIDTH;col++) {
        uint16_t x=reverse ? LCD_WIDTH-1-col : col;
#else
    for (uint16_t x = 0; x < LCD_WIDTH; x++) {
#endif
        /* One transform, shared with the full path — see trace_map_prep. */
        int16_t y1 = a1.on ? trace_y_fine(&a1, avg_fine(b1, a1.fr, x)) : (int16_t)SCOPE_MID_Y;
        int16_t y2 = a2.on ? trace_y_fine(&a2, avg_fine(b2, a2.fr, x)) : (int16_t)SCOPE_MID_Y;

        /* 2-px dot plus a span to the previous sample, so steep edges draw
         * as connected verticals instead of the full path's dotted gaps. */
        int16_t lo1 = y1, hi1 = y1 + 1, lo2 = y2, hi2 = y2 + 1;
#ifdef DISPLAY_PIPELINE
        if (reverse && x>0) {
            if (a1.on) p1=trace_y_fine(&a1,avg_fine(b1,a1.fr,x-1));
            if (a2.on) p2=trace_y_fine(&a2,avg_fine(b2,a2.fr,x-1));
        }
#endif
        if (x > 0) {
            if (p1 < lo1) lo1 = p1;
            if (p1 > hi1) hi1 = p1;
            if (p2 < lo2) lo2 = p2;
            if (p2 > hi2) hi2 = p2;
        }
        p1 = y1;
        p2 = y2;

#ifdef DISPLAY_PIPELINE
        /* Column x spans A[x-1] to A[x]. Include the intervening
         * conversion without changing pan, cursors or time per pixel. */
        if (screen.paired && a1.on && x>0) {
            unsigned i=(unsigned)(b1-view_ch1())+x;
            int y=trace_y_fine(&a1,256*screen.combined[2*i-1]);
            if (y<lo1) lo1=y;
            if (y>hi1) hi1=y;
        }
        if (shown_env) {
            const uint16_t *e=shown_env->bound[0][x];
            if (a1.on) {
                int l=trace_y_fine(&a1,e[1]), h=trace_y_fine(&a1,e[0]);
                if (l<lo1) lo1=l;
                if (h>hi1) hi1=h;
            }
            e=shown_env->bound[1][x];
            if (a2.on) {
                int l=trace_y_fine(&a2,e[1]), h=trace_y_fine(&a2,e[0]);
                if (l<lo2) lo2=l;
                if (h>hi2) hi2=h;
            }
        }
        /* Old and new spans form the complete damage for a column when
         * its background and markers are unchanged. Restore pixels from
         * the composited grid, never from a quantized screenshot. */
        uint8_t cur[4]={lo1,hi1,lo2,hi2};
        present_damage_t area=present_damage(previous[x],cur,a1.on,a2.on);
        unsigned first=area.first,end=area.end;
        memcpy(previous[x],cur,sizeof cur);
        if (patch && shown_map) {
            /* Merge trail and live damage into one window per column,
             * naturally falling back to the full column on dense traces. */
            const uint32_t *bits=shown_map->changed[x];
            if (bits[0] || bits[1]) {
                unsigned lo=bits[0] ? __builtin_ctz(bits[0]) : 32+__builtin_ctz(bits[1]);
                unsigned hi=bits[1] ? 64-__builtin_clz(bits[1]) : 32-__builtin_clz(bits[0]);
                lo=SCOPE_TOP+lo*4;
                hi=SCOPE_TOP+hi*4+(display_quality!=0);
                if (lo<first) first=lo;
                if (hi>end) end=hi;
            }
        }
        if (patch && first>=end) continue;
#endif
        /* Mask overlay for this column: the strip colour and whether either
         * trace is painted as outside the mask. */
        bool     mdot = false;
        uint16_t mstrip = mask_strip_color((int)x, th, &mdot);
        uint16_t tc1 = mask_px_fail(0, (int)x) ? th->warning : th->ch1;
        uint16_t tc2 = mask_px_fail(1, (int)x) ? th->warning : th->ch2;
        /* Mask bounds (dotted, every other column), through each band's own
         * projection used for the trace. -1 = none. */
        int16_t bl1 = -1, bh1 = -1, bl2 = -1, bh2 = -1;
        if (g_mask_bounds_on && MASK_BOUND_DOT(x)) {
            uint8_t lo, hi;
            if (a1.on && scope_mask_bound_at(0, (int)x, g_trig_x_actual, &lo, &hi)) {
                bl1 = trace_y(&a1, lo); bh1 = trace_y(&a1, hi);
            }
            if (a2.on && scope_mask_bound_at(1, (int)x, g_trig_x_actual, &lo, &hi)) {
                bl2 = trace_y(&a2, lo); bh2 = trace_y(&a2, hi);
            }
        }

        /* The popup is a HOLE in the live band, not a layer: its glyphs are
         * the one thing this compositor cannot recompute per pixel, so the
         * column is emitted as up to two segments that step around the box.
         * When the countdown ends the hole closes and the very next live
         * frame paints the band back over it — no full repaint at either
         * end, which is the whole point of the change. */
        int mk_lo, mk_hi;                              /* trigger-position marker */
        trig_marker_rows((int)x, &mk_lo, &mk_hi);

        uint16_t seg_top[2], seg_bot[2];
        uint8_t  nseg = 1;
        seg_top[0] = SCOPE_TOP;
        seg_bot[0] = band_bot;
        if (hole && x >= POPUP_X && x < POPUP_X + POPUP_W) {
            seg_bot[0] = hole_top;
            seg_top[1] = hole_bot;
            seg_bot[1] = band_bot;
            nseg = 2;
        }

#ifdef DISPLAY_PIPELINE
        /* A popup already consumes the second window. Persistence can
         * dirty the middle independently of the current trace bounds. */
        if (patch && nseg==1 && !shown_map && area.gap_end &&
            area.gap_first>SCOPE_TOP && area.gap_end<band_bot) {
            seg_bot[0]=(uint16_t)area.gap_first;
            seg_top[1]=(uint16_t)area.gap_end;
            seg_bot[1]=band_bot;
            nseg=2;
        }
#endif
        for (uint8_t sg = 0; sg < nseg; sg++) {
#ifdef DISPLAY_PIPELINE
        if (patch) {
            if (seg_top[sg]<first) seg_top[sg]=first;
            if (seg_bot[sg]>end) seg_bot[sg]=end;
        }
#endif
        if (seg_bot[sg] <= seg_top[sg]) continue;
        /* Compose the segment, then send it in one blit (EXP-97). Through
         * lcd_write_data() each pixel was a call plus a palette lookup for
         * the screenshot shadow: 285 cycles a pixel, 64 ms a frame, with
         * other tasks taking under 1 ms of it. lcd_blit_rect does the
         * shadow a run at a time, as the FFT columns already do. */
        uint16_t *cp = live_col;
        uint16_t gr = (uint16_t)((seg_top[sg] - SCOPE_TOP) % grid_px);   /* rows past a grid line */
        for (uint16_t y = seg_top[sg]; y < seg_bot[sg]; y++) {
            uint16_t c;
            const bool grid_row = (gr == 0);
            if (++gr == grid_px) gr = 0;
            /* Z-order matches the full path: CH2 painted after CH1 there,
             * so CH2 wins here; trace over trigger line over grid. */
            const int mr = (int)y - (int)SCOPE_TOP;
            if (x < 4 && en1 && abs((int)y - g1) <= 3-(int)x)
                c = th->ch1;
            else if (x < 4 && en2 && abs((int)y - g2) <= 3-(int)x)
                c = th->ch2;
            else if (mr >= mk_lo && mr < mk_hi)
                c = th->trigger;
            else if (mstrip && y >= band_bot - MASK_STRIP_H &&
                     (!mdot || ((x + y) & 1u) == 0u))
                c = mstrip;
            else if (a2.on && (int16_t)y >= lo2 && (int16_t)y <= hi2)
                c = tc2;
            else if (a1.on && (int16_t)y >= lo1 && (int16_t)y <= hi1)
                c = tc1;
            else if ((int16_t)y == bl1 || (int16_t)y == bh1 ||
                     (int16_t)y == bl2 || (int16_t)y == bh2)
                c = th->text_secondary;
            else if ((int16_t)y == trig_y && (x & trig_step) == 0 && x < LCD_WIDTH - 6)
                c = th->trigger;
            else if (y == mid_y || x == LCD_WIDTH / 2)
                c = th->grid_center;
            else if (((x & 31u) == 0 && (y & 1u) == 0) ||
                     (grid_row && (x & 1u) == 0))
                c = th->grid;
            else
                c = th->background;
#ifdef DISPLAY_PIPELINE
            if (shown_map && (c==th->background || c==th->grid || c==th->grid_center))
                c=trace_trail(x,mr,c,th->ch1,th->ch2);
#endif
            *cp++ = c;
        }
        lcd_blit_rect(x, seg_top[sg], 1, (uint16_t)(seg_bot[sg] - seg_top[sg]), live_col);
        }
    }

#ifdef DISPLAY_PIPELINE
    lcd_dma_drain();
    previous_valid=true;
#endif
    /* ⚠ Measurement badges are NOT refreshed here — REVERTED 2026-08-14.
     * DO NOT REINSTATE WITHOUT READING THIS.
     *
     * Calling draw_measurement_badges() from this function KILLED ACQUISITION
     * on the bench: OK: reached exactly 20 and stopped, TO: climbed forever,
     * and it survived two full FPGA power cycles and a pinhole reset.
     * Reproduced on BOTH guest-persist and guest-coldtrace, so it was not the
     * settings-persistence work. Before the edit, OK: ran past 191,000.
     *
     * Why: the measurement passes read 1024 samples from BOTH channel buffers,
     * three times each, from the DISPLAY task — while the acquisition task is
     * writing those same buffers over SPI3.
     *
     * The badges do need refreshing (they otherwise latch "--" from scope
     * entry, where fpga.c has just cleared data_ready, and B2's redraw gating
     * means no further full repaint is triggered). But the fix belongs on the
     * other side: give the redraw epoch a measurement-generation term so a
     * full repaint happens when new samples land, instead of doing 6 KB of
     * analysis inline on the capture-rate path.
     *
     * Cost of leaving it out: stale badges — a display bug. The version that
     * was here was a data-loss bug. Prefer the display bug. */

#ifdef SCOPE_DEBUG_OVERLAY
    /* Keep the counters moving; opaque fixed-width lines, no strip refill. */
    draw_scope_debug(th);
#endif
}

/* ═══════════════════════════════════════════════════════════════════
 * FFT views — scope_state and the display-owned snapshot
 * ═══════════════════════════════════════════════════════════════════ */

#ifdef FEATURE_FFT

/* ── Display reference auto-ranging ─────────────────────────────────
 *
 * fft_process() reports magnitude in dB relative to ONE ADC COUNT
 * (20*log10(|X| * 2/N), |X| in counts) — not dBFS. A full-scale signal
 * therefore peaks near 20*log10(32767) = 90 dB, and the configured default
 * ref_level_db = 0.0 puts the top of the display ~90 dB BELOW the signal:
 * every populated bin clamps to normalized = 0, i.e. the top colour of the
 * ramp. Measured on the host with the same synthetic 1 kHz square the UI
 * feeds itself (scratch probe, 2026-08-13): peak = 84.4 dB, and 318 of the
 * 320 waterfall columns land in the RED band. That is the "hot red field
 * with thin nulls" seen on the bench the same day.
 *
 * Fix: track the observed peak instead of hard-coding a magic 90. The
 * reference follows frame_max + headroom, moving up immediately (so a
 * growing signal never clips against the top) and easing down slowly
 * through a dead band (so a jittering peak does not make the colours
 * breathe). cfg->ref_level_db is preserved as a USER TRIM applied on top,
 * which keeps fft_adjust_ref_level() meaningful.
 *
 * Known limit, stated rather than hidden: this ranges off the peak only. A
 * spectrum with no dynamic range (broadband noise and nothing else) has its
 * mean within ~10-15 dB of its peak and will still render as a flat, fairly
 * hot field. That is a true statement about such a signal; distinguishing it
 * would need a floor estimator as well, which is not warranted until real
 * captured data (rather than the synthetic square below) drives this view.
 */
#define FFT_REF_HEADROOM_DB   6.0f   /* keep the peak just below the top    */
#define FFT_REF_DEAD_BAND_DB  3.0f   /* ignore downward wobble below this   */
#define FFT_REF_DECAY         0.10f  /* per-frame fraction on the way down  */

static float fft_ref_tracked = 0.0f;
static bool  fft_ref_primed  = false;

/* ── Where the spectrum views get their samples ──────────────────────
 *
 * Until 2026-08-13 every FFT view — spectrum, split and waterfall — called
 * test_signal_generate() unconditionally and analysed a synthetic 1 kHz
 * square. Cold-boot capture started working that same day and none of them
 * lit up, because none of them was ever connected to the ADC. Worse, the
 * views did not say so: a user could not tell the spectrum of their probe
 * from the spectrum of a constant compiled into the firmware.
 *
 * Since then: the live CH1 record if there is one, and the view is LABELLED
 * with what it got. Same gate as the trace (view_ready()), same
 * tear-check as the measurement badges (frame generation counter).
 *
 * 2026-09-15 (FFT-live S1):
 *  - Sample 0 is skipped (SCOPE_RECORD_HEAD_SKIP, the
 *    trace's SEAM_GUARD): 1023 samples go into the transform (896 until
 *    EXP-94, 2026-12-16, which also raised every bin by 1.15 dB),
 *    windowed over the record rather than over the transform length
 *    (fft.c FFT_WINDOW_AT).
 *  - The frequency axis is REAL on measured timebase codes: the rate comes
 *    from scope_timebase_sample_rate() for the code in force, and is
 *    refused (0 -> bins, "--") when the code is unmeasured OR when the
 *    display's code and the FPGA's reg-0x01 code disagree — the same rule
 *    `fpga scope freq` applies. A confident wrong number is the failure
 *    mode this project keeps finding; "--" is not.
 *  - In the live-capture builds (FPGA_WARM_HANDOFF_TEST) the synthetic
 *    source is compiled OUT: with no capture yet the views say so and draw
 *    nothing, so the demo signal is unreachable there by construction
 *    (spec S1). Plain `guest` and `emu` keep the demo, labelled DEMO.
 */
typedef enum {
    FFT_SRC_NONE = 0,   /* live build, no capture yet: nothing to analyse */
    FFT_SRC_DEMO,       /* synthetic 1 kHz square at FFT_DEMO_SAMPLE_RATE_HZ */
    FFT_SRC_LIVE        /* CH1 acquisition record, head skipped */
} fft_src_t;

#define FFT_DEMO_SAMPLE_RATE_HZ  44100.0f

#define FFT_DEMO_REACHABLE SCOPE_DEMO_REACHABLE   /* ui.h */

/* Sample rate the live spectrum may claim, 0 when it may not. */
static float fft_live_rate_in_force(void)
{
    const scope_state_t *ss = scope_state_get();
#ifdef DISPLAY_PIPELINE
    if (screen.rate!=ss->timebase_idx) return 0.0f;
#endif
    if (fpga_acq_rate_idx_get() != ss->timebase_idx)
        return 0.0f;                         /* display and hardware disagree */
#ifdef FPGA_WATERFALL
    if (screen.paired) return 2.0f*scope_timebase_sample_rate(ss->timebase_idx);
#endif
    return scope_timebase_sample_rate(ss->timebase_idx);
}

static fft_src_t fft_prepare_input(int16_t *sbuf, uint16_t *n_out,
                                   float *fs_out)
{
    const volatile uint8_t *b = view_ch1();
    *n_out = 0;
    *fs_out = 0.0f;

    /* A peak-detect record still in the buffer (the view changed while paused,
     * or a moment ago) is not evenly spaced: no spectrum from it. */
    if (view_ready() && view_peak())
        return FFT_SRC_NONE;
    if (view_ready() && b != NULL) {
        uint16_t n = 0;
        for (int attempt = 0; attempt < 3; attempt++) {
            uint32_t g0 = view_gen();
#ifdef FPGA_WATERFALL
            if (screen.paired)
                n=fft_live_contiguous(screen.combined+CH1_PAIR_SKIP,
                                      CH1_PAIR_SIZE-CH1_PAIR_SKIP,sbuf,FFT_INPUT_CAPACITY);
            else if (screen.waterfall)
                n=fft_live_contiguous((const uint8_t *)b,FPGA_ADC_BUF_SIZE,sbuf,FPGA_ADC_BUF_SIZE);
            else
#endif
            n = fft_live_prepare((const uint8_t *)b, FPGA_ADC_BUF_SIZE,
                                 sbuf, FPGA_ADC_BUF_SIZE);
            fft_live_add_frac(sbuf, (const int8_t *)view_frac(b), n);
            if ((g0 & 1u) == 0u && view_gen() == g0)
                break;
        }
        *fs_out = fft_live_rate_in_force();
        fft_set_sample_rate(*fs_out);
        *n_out = n;
        return FFT_SRC_LIVE;
    }

#if FFT_DEMO_REACHABLE
    fft_set_sample_rate(FFT_DEMO_SAMPLE_RATE_HZ);
    test_signal_generate(TEST_SIG_SQUARE, sbuf,
                         FFT_SIZE, FFT_DEMO_SAMPLE_RATE_HZ,
                         1000.0f, 0.0f, 0.8f);
    *fs_out = FFT_DEMO_SAMPLE_RATE_HZ;
    *n_out = FFT_SIZE;
    return FFT_SRC_DEMO;
#else
    return FFT_SRC_NONE;
#endif
}

/* Frequency-axis end labels for the visible bin span: hertz on a measured
 * code, "--" otherwise. Drawn along the bottom edge of the region. */
static void draw_fft_axis_labels(uint16_t y_bot, float fs,
                                 uint16_t zoom_start, uint16_t zoom_end)
{
    const theme_t *palette_theme=theme_get();
    char lbl[12];
    fft_live_axis_label(fs, FFT_SIZE, zoom_start, lbl, sizeof(lbl));
    /* Opaque on black: the bars fill the bottom of the region, and grey
     * transparent text on amber bars was invisible on the bench (FFT-live
     * S2, 2026-09-22). fg == bg means transparent in font_draw_char(). */
    font_draw_string(2, y_bot - 10, lbl, palette_theme->text_primary, palette_theme->background, &font_small);
    fft_live_axis_label(fs, FFT_SIZE, zoom_end, lbl, sizeof(lbl));
    font_draw_string_right(LCD_WIDTH - 2, y_bot - 10, lbl,
                           palette_theme->text_primary, palette_theme->background, &font_small);
}

static float fft_display_ref(const fft_config_t *cfg, const float *data,
                             uint16_t start_bin, uint16_t end_bin)
{
    if (end_bin >= FFT_BINS) end_bin = FFT_BINS - 1;
    if (start_bin > end_bin) start_bin = end_bin;

    float peak = data[start_bin];
    uint16_t b;
    for (b = (uint16_t)(start_bin + 1); b <= end_bin; b++)
        if (data[b] > peak) peak = data[b];

    float target = peak + FFT_REF_HEADROOM_DB;

    if (!fft_ref_primed) {
        fft_ref_tracked = target;
        fft_ref_primed = true;
    } else if (target > fft_ref_tracked) {
        fft_ref_tracked = target;                       /* attack: immediate */
    } else if (fft_ref_tracked - target > FFT_REF_DEAD_BAND_DB) {
        fft_ref_tracked += (target - fft_ref_tracked) * FFT_REF_DECAY;
    }

    return fft_ref_tracked + cfg->ref_level_db;
}

/*
 * Flicker-free repaint. There is no frame buffer: every pixel the LCD shows
 * was last written directly, so anything erased and redrawn is visibly
 * missing for the time in between.
 *
 * 2026-11-09 (#74, marcnnn): the old version blanked the whole region every
 * frame and drew bars, grid, labels and tags on top. Now nothing is blanked
 * ahead of time and each column is repainted in one pass, header first.
 *
 * 2026-12-16: each column is COMPOSED in RAM (fft_col) -- black, the bar,
 * grid dots, max-hold, and the pixels of every label, marker and tag that
 * covers it (font_column_alpha()) -- and then sent in ONE address window.
 * Every pixel is written once per frame with its final value, so nothing on
 * screen is ever erased: the dB scale, the peak tags and the axis labels no
 * longer blink as the columns under them are repainted (seen on unit #1).
 * It is also cheaper: one window per column instead of about five, and
 * labels no longer cost a window per foreground pixel.
 *
 * Writing a pixel with the value it already has is invisible; that is the
 * whole trick.
 */
#define FFT_OVL_MAX 14
typedef struct {
    uint16_t x0, x1;         /* columns it covers, [x0, x1) */
    uint16_t x, y;           /* text origin; for a marker, the peak point */
    uint16_t fg;
    uint8_t  kind;           /* FFT_OVL_* */
    char     text[12];
} fft_overlay_t;

enum {
    FFT_OVL_TEXT_OPAQUE = 0, /* fg on black: dB scale, axis end labels */
    FFT_OVL_TEXT,            /* fg only: harmonic tags */
    FFT_OVL_MARKER,          /* the red caret over a peak */
};

/* One composed column, top to bottom. Static: the display task draws one
 * column at a time and nothing else uses it. */
#define fft_col render_line

static void fft_ovl_text(fft_overlay_t *o, uint8_t kind, uint16_t x, uint16_t y,
                         uint16_t fg, const char *text)
{
    o->kind = kind; o->x = x; o->y = y; o->fg = fg;
    strncpy(o->text, text, sizeof(o->text) - 1);
    o->text[sizeof(o->text) - 1] = '\0';
    o->x0 = x;
    uint32_t x1 = (uint32_t)x + font_string_width(o->text, &font_small);
    o->x1 = (uint16_t)(x1 > LCD_WIDTH ? LCD_WIDTH : x1);
}

/* Paint the overlay's pixels in column x into col[], whose row 0 is screen
 * row col_top and which holds rows [col_top, col_bot). */
static void fft_ovl_column(const fft_overlay_t *o, uint16_t x, uint16_t *col,
                           uint16_t col_top, uint16_t col_bot)
{
    const theme_t *palette_theme=theme_get();
    if (o->kind == FFT_OVL_MARKER) {
        /* same four pixels as before: a caret two and three rows up */
        if (x == o->x && o->y >= col_top + 3u && o->y - 3u < col_bot)
            col[o->y - 3u - col_top] = palette_theme->warning;
        if (o->y >= col_top + 2u && o->y - 2u < col_bot)
            col[o->y - 2u - col_top] = palette_theme->warning;
        return;
    }
    uint8_t alpha[32];
    font_column_alpha(o->text, (uint16_t)(x - o->x), &font_small, alpha);
    for (uint8_t r = 0; r < font_small.height; r++) {
        const uint16_t row = (uint16_t)(o->y + r);
        if (row < col_top || row >= col_bot) continue;
        uint16_t bg = o->kind == FFT_OVL_TEXT_OPAQUE ? palette_theme->background : col[row-col_top];
        col[row-col_top] = font_blend(bg, o->fg, alpha[r]);
    }
}

#ifdef DISPLAY_PIPELINE
#include "spectrum_display.inc"
#else
/* The FFT result points into the pool. Reuse it only while the same
 * capture, pool tenancy and transform configuration are still valid. */
static void fft_view_process(int16_t *samples,uint16_t count)
{
    fft_process(samples,count,&fft_result);
}
#endif

static void draw_fft_region(uint16_t y_top, uint16_t height)
{
    const theme_t *palette_theme=theme_get();
    const fft_config_t *cfg = fft_get_config();
    uint16_t y_bot = y_top + height;
    const uint16_t hdr_bot = (uint16_t)(y_top + 2 + font_small.height + 1);

#ifdef DISPLAY_PIPELINE
    drawstat_mark_t dm;
    drawstat_begin(&dm);
    float fs;
    const bool live=true;
    if (!analyze(false,&fs)) {
        lcd_fill_rect(0,y_top,LCD_WIDTH,height,palette_theme->background);
        font_draw_string(4,y_top+2,"FFT: waiting for capture",palette_theme->text_secondary,palette_theme->background,&font_small);
        return;
    }
    bool patch=sw->valid && sw->top==y_top && sw->bottom==y_bot && plot->range==cfg->db_range;
    sw->valid=false;
#else
    int16_t *sbuf = fft_get_sample_buf();
    if (!sbuf) {            /* FFT not initialized: do not leave old pixels */
        lcd_fill_rect(0, y_top, LCD_WIDTH, height, palette_theme->background);
        return;
    }
    uint16_t nsamp = 0;
    float fs = 0.0f;
    drawstat_mark_t dm;
    drawstat_begin(&dm);
    fft_src_t src = fft_prepare_input(sbuf, &nsamp, &fs);
    if (src == FFT_SRC_NONE || nsamp == 0) {
        lcd_fill_rect(0, y_top, LCD_WIDTH, height, palette_theme->background);
        font_draw_string(4, y_top + 2, "FFT: waiting for capture",
                         palette_theme->text_secondary, palette_theme->background, &font_small);
        return;
    }
    bool live = (src == FFT_SRC_LIVE);
    fft_view_process(sbuf, nsamp);
#endif
    drawstat_end(DS_FFT_MATH, &dm);

    const float *draw_data = (fft_result.avg_db != NULL)
                             ? fft_result.avg_db : fft_result.level_db;

    uint16_t zoom_start = cfg->zoom_start_bin;
    uint16_t zoom_end = cfg->zoom_end_bin;
    uint16_t zoom_span = zoom_end - zoom_start;
    uint16_t x;

    /* Same auto-ranged reference the waterfall uses: with the configured
     * ref_level_db = 0 every bar pinned to full height, because the dB scale
     * is relative to one count, not to full scale. See fft_display_ref().
     * Rounded up to a whole dB so the scale labels, which are integers, sit
     * exactly on their grid lines instead of up to 1 dB off. */
#ifdef DISPLAY_PIPELINE
    if (sw->reference_id!=screen.id || !fft_ref_primed) {
        sw->reference_id=screen.id;
        sw->reference=fft_display_ref(cfg,draw_data,zoom_start,zoom_end)-cfg->ref_level_db;
    }
    float ref_db=ceilf(sw->reference+cfg->ref_level_db);
#else
    float ref_db = ceilf(fft_display_ref(cfg, draw_data, zoom_start, zoom_end));
#endif
    float range_db = cfg->db_range;

    /* dB maps onto the rows BELOW the header, [hdr_bot, y_bot). Mapping it
     * from y_top while clamping bars at hdr_bot flattened the top few dB
     * against the header in the split view and hid the main peak's marker
     * (#74 review, 2026-11-27). */
    const uint16_t plot_top = hdr_bot;
    const float plot_h = (float)(y_bot - hdr_bot);

    /* ── Header strip: opaque text on black, never touched below ── */
    {
        char hdr[40];
        char freq_str[16];
        uint16_t color = live ? palette_theme->text_primary : palette_theme->highlight;
        const char *tag = live ? "LIVE CH1" : "DEMO sq";
        if (fft_result.num_peaks == 0) {
            snprintf(hdr, sizeof(hdr), "%s", live ? "LIVE CH1" : "DEMO SIGNAL");
        } else if (fft_live_axis_known(fs)) {
            fft_live_format_hz(fft_result.peaks[0].freq_hz, freq_str,
                               sizeof(freq_str));
            snprintf(hdr, sizeof(hdr), "%s  pk %s", tag, freq_str);
        } else {
            snprintf(hdr, sizeof(hdr), "%s  pk bin %u  --", tag,
                     (unsigned)fft_result.peaks[0].bin);
        }
#ifdef DISPLAY_PIPELINE
        if (!patch || strcmp(plot->header,hdr)) {
            strcpy(plot->header,hdr);
#endif
        const char *win_names[] = { "Rect", "Hann", "Hamm", "BHar", "Flat" };
        const char *win_name = (cfg->window < FFT_WINDOW_COUNT)
                               ? win_names[cfg->window] : "?";
        const uint16_t hw = font_string_width(hdr, &font_small);
        const uint16_t ww = font_string_width(win_name, &font_small);
        const uint16_t wx = (uint16_t)(LCD_WIDTH - 4 - ww);

        lcd_fill_rect(0, y_top, LCD_WIDTH, 2, palette_theme->background);
        lcd_fill_rect(0, y_top + 2, 4, font_small.height, palette_theme->background);
        font_draw_string(4, y_top + 2, hdr, color, palette_theme->background, &font_small);
        if (4 + hw < wx)
            lcd_fill_rect(4 + hw, y_top + 2, wx - 4 - hw, font_small.height, palette_theme->background);
        font_draw_string(wx, y_top + 2, win_name, palette_theme->text_secondary, palette_theme->background, &font_small);
        lcd_fill_rect(wx + ww, y_top + 2, LCD_WIDTH - wx - ww, font_small.height, palette_theme->background);
        lcd_fill_rect(0, y_top + 2 + font_small.height, LCD_WIDTH, 1, palette_theme->background);
#ifdef DISPLAY_PIPELINE
        }
#endif
    }

    /* ── Grid rows (every 10 dB), and the overlays, laid out up front ── */
    uint16_t grid_y[16];
    uint8_t n_grid = 0;
    fft_overlay_t ovl[FFT_OVL_MAX]={0};
    uint8_t n_ovl = 0;
    float db;
    for (db = ref_db; db > ref_db - range_db && n_grid < 16; db -= 10.0f) {
        float normalized = (ref_db - db) / range_db;
        uint16_t y = plot_top + (uint16_t)(normalized * plot_h);
        if (y >= hdr_bot && y < y_bot)
            grid_y[n_grid++] = y;
    }

    if (height > 80) {
        for (db = ref_db; db > ref_db - range_db; db -= 20.0f) {
            float normalized = (ref_db - db) / range_db;
            uint16_t y = plot_top + (uint16_t)(normalized * plot_h);
            if (y > hdr_bot + 5 && y < y_bot - 8 && n_ovl < FFT_OVL_MAX) {
                char lbl[8];
                snprintf(lbl, sizeof(lbl), "%d", (int)db);
                fft_ovl_text(&ovl[n_ovl++], FFT_OVL_TEXT_OPAQUE, 2, (uint16_t)(y - 5),
                             palette_theme->text_secondary, lbl);
            }
        }
    }

    uint8_t p;
    for (p = 0; p < fft_result.num_peaks && p < 3; p++) {
        uint16_t peak_bin = fft_result.peaks[p].bin;
        if (peak_bin < zoom_start || peak_bin > zoom_end) continue;

        uint16_t peak_x = (uint16_t)((uint32_t)(peak_bin - zoom_start)
                          * LCD_WIDTH / zoom_span);
        float norm = (ref_db - fft_result.peaks[p].level_db) / range_db;
        if (norm < 0.0f) norm = 0.0f;
        uint16_t peak_y = plot_top + (uint16_t)(norm * plot_h);

        if (peak_y >= hdr_bot + 3 && peak_x > 2 && peak_x < LCD_WIDTH - 2 &&
            n_ovl < FFT_OVL_MAX) {
            fft_overlay_t *o = &ovl[n_ovl++];
            o->kind = FFT_OVL_MARKER; o->x = peak_x; o->y = peak_y;
            o->fg = palette_theme->warning; o->text[0] = '\0';
            o->x0 = (uint16_t)(peak_x - 1); o->x1 = (uint16_t)(peak_x + 2);
        }

        /* The per-peak harmonic tags ("Fund", "H2", ...) are RATIOS between
         * bins, so they stay true whatever the sample rate turns out to be --
         * unlike an absolute Hz figure, which is why one is drawn here and
         * the other is not. Kept below the header strip. */
        if (fft_result.peaks[p].label[0] != '\0' && peak_x > 8 &&
            peak_x < LCD_WIDTH - 30 && n_ovl < FFT_OVL_MAX) {
            int16_t tag_y = (int16_t)peak_y - 12;
            if (tag_y < (int16_t)hdr_bot) tag_y = (int16_t)hdr_bot;
            fft_ovl_text(&ovl[n_ovl++], FFT_OVL_TEXT, (uint16_t)(peak_x - 8),
                         (uint16_t)tag_y, palette_theme->highlight, fft_result.peaks[p].label);
        }
    }

    if (height > 80) {
        /* Frequency-axis end labels (same text as draw_fft_axis_labels):
         * opaque, because grey on amber bars was invisible (FFT-live S2). */
        for (uint8_t side = 0; side < 2 && n_ovl < FFT_OVL_MAX; side++) {
            char lbl[12];
            fft_live_axis_label(fs, FFT_SIZE, side ? zoom_end : zoom_start,
                                lbl, sizeof(lbl));
            uint16_t w = font_string_width(lbl, &font_small);
            fft_ovl_text(&ovl[n_ovl++], FFT_OVL_TEXT_OPAQUE,
                         side ? (uint16_t)(LCD_WIDTH - 2 - w) : 2u,
                         (uint16_t)(y_bot - 10), palette_theme->text_primary, lbl);
        }
    }

    /* ── One composed column at a time, one window each ── */
    drawstat_begin(&dm);
#ifdef DISPLAY_PIPELINE
    uint32_t plot_start=DWT->CYCCNT;
    bool labels=patch && (n_ovl!=plot->n || memcmp(ovl,plot->overlays,n_ovl*sizeof *ovl));
#endif
    const uint16_t col_top = hdr_bot;
    const uint16_t col_h = (uint16_t)(y_bot - col_top);
    for (x = 0; x < LCD_WIDTH; x++) {
        uint16_t bin = zoom_start + (uint16_t)((uint32_t)x * zoom_span / LCD_WIDTH);
        if (bin >= FFT_BINS) bin = FFT_BINS - 1;

        float dbv = draw_data[bin];
        float normalized = (ref_db - dbv) / range_db;
        if (normalized < 0.0f) normalized = 0.0f;
        if (normalized > 1.0f) normalized = 1.0f;

        uint16_t bar_top = plot_top + (uint16_t)(normalized * plot_h);
        if (bar_top < col_top) bar_top = col_top;
        if (bar_top > y_bot) bar_top = y_bot;
        uint16_t color;
        if (normalized < 0.25f) color = palette_theme->ch1;
        else if (normalized < 0.5f) color = palette_theme->success;
        else if (normalized < 0.75f) color = palette_theme->highlight;
        else color = palette_theme->text_primary;
#ifdef DISPLAY_PIPELINE
        bar_t cur={.color=color,.bar=bar_top};
        float level=0;
        unsigned strength=peak_at(&plot->peaks,sw->age,x,&level);
        if (strength) {
            float n=(ref_db-level)/range_db;
            unsigned row=plot_top+(unsigned)((n<0?0:n>1?1:n)*plot_h);
            if (row<bar_top && row<y_bot) {
                cur.trail=row;
                cur.trail_color=font_blend(palette_theme->background,palette_theme->highlight,strength+3);
            }
        }
        if (fft_result.max_hold_db && !(x&1u)) {
            float n=(ref_db-fft_result.max_hold_db[bin])/range_db;
            if (n>=0 && n<1) cur.hold=plot_top+(uint16_t)(n*plot_h);
        }
        unsigned first=col_top,end=y_bot;
        if (patch) {
            const bar_t old=plot->bars[x];
            bool overlay=false;
            if (labels) {
                for (unsigned j=0;j<n_ovl;j++) if (x>=ovl[j].x0 && x<ovl[j].x1) overlay=true;
                for (unsigned j=0;j<plot->n;j++) {
                    const fft_overlay_t *o=plot->overlays+j;
                    if (x>=o->x0 && x<o->x1) overlay=true;
                }
            }
            if (!overlay) {
                if (!memcmp(&cur,&old,sizeof cur)) continue;
                first=cur.bar<old.bar?cur.bar:old.bar;
                if (cur.color==old.color) end=cur.bar>old.bar?cur.bar:old.bar;
                uint8_t marks[]={cur.trail,old.trail,cur.hold,old.hold};
                for (unsigned j=0;j<4;j++) if (marks[j]) {
                    if (marks[j]<first) first=marks[j];
                    if (marks[j]>=end) end=marks[j]+1u;
                }
            }
        }
        plot->bars[x]=cur;
        if (first>=end) continue;
#endif
        uint16_t r = 0;
        for (; r < bar_top - col_top; r++) fft_col[r] = palette_theme->background;
        for (; r < col_h; r++)             fft_col[r] = color;

        if ((x & 3u) == 0u)
            for (uint8_t g = 0; g < n_grid; g++)
                fft_col[grid_y[g] - col_top] = palette_theme->grid;

#ifdef DISPLAY_PIPELINE
        if (cur.trail) fft_col[cur.trail-col_top]=cur.trail_color;
        if (cur.hold) fft_col[cur.hold-col_top]=palette_theme->warning;
#else
        if (fft_result.max_hold_db != NULL && (x & 1u) == 0u) {
            float mh_norm = (ref_db - fft_result.max_hold_db[bin]) / range_db;
            if (mh_norm >= 0.0f && mh_norm <= 1.0f) {
                uint16_t mh_y = plot_top + (uint16_t)(mh_norm * plot_h);
                if (mh_y >= col_top && mh_y < y_bot)
                    fft_col[mh_y - col_top] = palette_theme->warning;
            }
        }

#endif
        for (uint8_t i = 0; i < n_ovl; i++)
            if (x >= ovl[i].x0 && x < ovl[i].x1)
                fft_ovl_column(&ovl[i], x, fft_col, col_top, y_bot);

#ifdef DISPLAY_PIPELINE
        lcd_blit_rect(x,first,1,end-first,fft_col+(first-col_top));
#else
        lcd_blit_rect(x, col_top, 1, col_h, fft_col);
#endif
    }
#ifdef DISPLAY_PIPELINE
    lcd_dma_drain();
    memcpy(plot->overlays,ovl,n_ovl*sizeof *ovl);
    plot->n=n_ovl;
    plot->range=range_db;
    sw->top=y_top;
    sw->bottom=y_bot;
    sw->valid=true;
    uint32_t cost=DWT->CYCCNT-plot_start;
    if (cost>display_stats.plot_max) display_stats.plot_max=cost;
#endif
    drawstat_end(DS_FFT_COLS, &dm);
}

void draw_fft_screen(void)
{
    const theme_t *palette_theme=theme_get();
    /* Only the 2-px margins are blanked here; draw_fft_region() repaints
     * every column of its own area in one pass (no full-area clear, which
     * flickered at the redraw rate). */
#ifdef DISPLAY_PIPELINE
    if (!spectrum_owned() || sw->view!=scope_view || !sw->valid || sw->top!=SCOPE_TOP+2)
#endif
    {
        lcd_fill_rect(0, SCOPE_TOP, LCD_WIDTH, 2, palette_theme->background);
        lcd_fill_rect(0, SCOPE_TOP + SCOPE_H - 2, LCD_WIDTH, 2, palette_theme->background);
    }
    draw_fft_region(SCOPE_TOP + 2, SCOPE_H - 4);
}

void draw_split_screen(uint32_t frame)
{
    const theme_t *palette_theme=theme_get();
    /* Flicker-free like draw_fft_region(): nothing is blanked ahead of time.
     * Each column of the top band is composed in RAM -- black, its grid
     * dots, the centre line, the trace pixel, the DEMO label -- and sent in
     * one window, so every pixel is written once with its final value. The
     * old version cleared the whole split area every frame and flickered
     * hard on the bench (2026-11-09). */
    uint16_t scope_top = SCOPE_TOP;
    uint16_t scope_bot = SCOPE_TOP + SCOPE_H / 2 - 1;
    uint16_t scope_mid = (scope_top + scope_bot) / 2;
    uint16_t band_h = (uint16_t)(scope_bot - scope_top);
    uint16_t x;

#ifdef DISPLAY_PIPELINE
    /* Analyze before drawing the upper band so both halves share the same
     * snapshot and any new mapping invalidates both caches together. */
    const uint16_t divider_y=SCOPE_TOP+SCOPE_H/2;
    const uint16_t fft_top=divider_y+1,fft_h=SCOPE_H/2-2;
    bool patch=spectrum_owned() && sw->wave_valid && sw->top==fft_top;
    draw_fft_region(fft_top,fft_h);
    const bool cache_wave=spectrum_owned() && sw->view==SCOPE_VIEW_SPLIT;
    patch=patch && cache_wave && sw->wave_valid && sw->valid;
    if (!patch) {
        lcd_fill_rect(0,divider_y,LCD_WIDTH,1,palette_theme->grid_center);
        lcd_fill_rect(0,fft_top+fft_h,LCD_WIDTH,SCOPE_TOP+SCOPE_H-fft_top-fft_h,palette_theme->background);
    }
#endif
    /* Top half: the real CH1 record when there is one. Half-height, so the
     * same y-transform as the full trace with SCOPE_H replaced by the band
     * height — one screen column is still one sample. */
    const volatile uint8_t *b1 = view_ch1();
    bool trace_live = view_ready() && b1 != NULL;
    int wave_start = pan_start(SCOPE_RECORD_HEAD_SKIP, pan_x, FPGA_ADC_BUF_SIZE, LCD_WIDTH);
    aligned_start = SCOPE_RECORD_HEAD_SKIP;

    static const int8_t sin_lut[64] = {
         0, 10, 19, 29, 38, 47, 56, 63, 71, 77, 83, 88, 92, 96, 98, 99,
        100, 99, 98, 96, 92, 88, 83, 77, 71, 63, 56, 47, 38, 29, 19, 10,
         0,-10,-19,-29,-38,-47,-56,-63,-71,-77,-83,-88,-92,-96,-98,-99,
       -100,-99,-98,-96,-92,-88,-83,-77,-71,-63,-56,-47,-38,-29,-19,-10,
    };

    /* The DEMO label is composited into the columns like the FFT's labels,
     * so it does not blink as they are repainted. */
    fft_overlay_t demo;
    fft_ovl_text(&demo, FFT_OVL_TEXT, 4, (uint16_t)(scope_top + 2), palette_theme->highlight,
                 "DEMO TRACE");
    const uint16_t col_h = (uint16_t)(band_h + 1);   /* scope_top..scope_bot */

    for (x = 0; x < LCD_WIDTH; x++) {
        int16_t wy = -1;
        if (trace_live) {
            /* Start past sample 0 (scope_record.h), like the trace. */
            if (x + wave_start < FPGA_ADC_BUF_SIZE)
                wy = (int16_t)scope_mid + pan_y[0] -
                     (int16_t)(((int16_t)b1[x + wave_start] - 128) * band_h / 256);
        } else if (SCOPE_DEMO_REACHABLE) {
            uint8_t idx = (uint8_t)((x * 4 + frame) & 0x3F);
            wy = (int16_t)(scope_mid - (sin_lut[idx] * 25 / 100));
        }
#ifdef DISPLAY_PIPELINE
        uint8_t row=wy>=(int)scope_top && wy<(int)scope_bot ? (uint8_t)wy:0;
        if (cache_wave) {
            uint8_t old=patch?plot->wave[x]:0;
            plot->wave[x]=row;
            if (patch) {
                if (row==old) continue;
                if (old) {
                    uint16_t bg=old==scope_mid?palette_theme->grid_center:
                        (!(x&31u) && !((old-scope_top)&1))?palette_theme->grid:palette_theme->background;
                    lcd_blit_rect(x,old,1,1,&bg);
                }
                if (row) {
                    uint16_t fg=palette_theme->ch1;
                    lcd_blit_rect(x,row,1,1,&fg);
                }
                continue;
            }
        }
#endif
        uint16_t r;
        for (r = 0; r < col_h; r++) fft_col[r] = palette_theme->background;
        if ((x & 31u) == 0u)
            for (r = 0; r < (uint16_t)(scope_bot - scope_top); r += 2)
                fft_col[r] = palette_theme->grid;
        fft_col[scope_mid - scope_top] = palette_theme->grid_center;

        if (wy >= (int16_t)scope_top && wy < (int16_t)scope_bot)
            fft_col[wy - scope_top] = palette_theme->ch1;

        if (SCOPE_DEMO_REACHABLE && !trace_live && x >= demo.x0 && x < demo.x1)
            fft_ovl_column(&demo, x, fft_col, scope_top, (uint16_t)(scope_top + col_h));

        lcd_blit_rect(x, scope_top, 1, col_h, fft_col);
    }
#ifdef DISPLAY_PIPELINE
    lcd_dma_drain();
    if (spectrum_owned()) sw->wave_valid=sw->valid;
#else
    uint16_t divider_y = SCOPE_TOP + SCOPE_H / 2;
    lcd_fill_rect(0, divider_y, LCD_WIDTH, 1, palette_theme->grid_center);

    /* draw_fft_region() repaints its own rows; blank only what lies below
     * it (the old full clear covered these too). */
    const uint16_t fft_top = (uint16_t)(divider_y + 1);
    const uint16_t fft_h = (uint16_t)(SCOPE_H / 2 - 2);
    draw_fft_region(fft_top, fft_h);
    if (fft_top + fft_h < SCOPE_TOP + SCOPE_H)
        lcd_fill_rect(0, (uint16_t)(fft_top + fft_h), LCD_WIDTH,
                      (uint16_t)(SCOPE_TOP + SCOPE_H - fft_top - fft_h), palette_theme->background);
#endif
}

/* Waterfall
 *
 * The 20 KB history buffer lives in the shared pool as a sub-tenant of the
 * FFT region (see SHMEM_FFT_WATERFALL_OFFSET) rather than in .bss. It cannot
 * be a pool owner of its own: this function calls fft_process(), so it only
 * ever runs while SHMEM_OWNER_FFT holds the pool, and claiming it separately
 * would evict the FFT it depends on.
 *
 * Only waterfall_row_idx, the generation counter and one assembled screen
 * line stay static — 645 bytes instead of 20,480.
 */
#define WATERFALL_ROWS  SHMEM_FFT_WATERFALL_ROWS
#define WATERFALL_COLS  SHMEM_FFT_WATERFALL_COLS
#ifndef DISPLAY_PIPELINE
static uint8_t waterfall_row_idx = 0;
static uint32_t waterfall_pool_generation = 0;
#endif

/* The row blit below sets one window across the full plot width per history
 * row and streams into it, so a history row must be exactly one screen line
 * wide. */
_Static_assert(WATERFALL_COLS == LCD_WIDTH,
               "waterfall row blit assumes one history column per screen pixel");

/*
 * One assembled screen line, 640 bytes. Colours are converted once per
 * history row and pushed row_height times, instead of being recomputed for
 * every sub-row. It is deliberately NOT the 20 KB history buffer's problem:
 * that lives in the shared pool (see shared_mem.h) precisely because it is
 * large, whereas one line is small enough that the pool's ownership
 * lifetime rules would cost more than they save.
 */
#define waterfall_line render_line

/*
 * Intensity -> colour, with a BLACK floor.
 *
 * intensity 0 = at/above the display reference, 255 = at/below the floor
 * (reference - db_range). The old ramp ended at pure blue, so the noise
 * floor painted the plot solid blue and only the very top 20% of the scale
 * was red; combined with the reference bug (see fft_display_ref) that made
 * the whole plot one flat colour. This one runs black -> blue -> cyan ->
 * yellow -> red in four equal 64-step segments, which is the conventional
 * spectrogram ordering and puts "nothing here" at black.
 */
static uint16_t intensity_to_color(uint8_t intensity)
{
    return theme_heat(255u-intensity);
}

#ifdef DISPLAY_PIPELINE
void draw_waterfall_screen(void)
{
    const theme_t *palette_theme=theme_get();
    const fft_config_t *cfg=fft_get_config();
    float fs;
    if (!analyze(false,&fs)) {
        lcd_fill_rect(0,SCOPE_TOP,LCD_WIDTH,SCOPE_H,palette_theme->background);
        font_draw_string(4,SCOPE_TOP+2,"WFALL: waiting for capture",palette_theme->text_secondary,palette_theme->background,&font_small);
        return;
    }
    wf_clock_t *w=&sw->wf;
    uint8_t (*pixels)[SPEC_W]=(void *)plot;
    uint32_t start=DWT->CYCCNT;
    unsigned height=SCOPE_H;
    bool full=!sw->valid || sw->top!=SCOPE_TOP || sw->bottom!=height;
    if (!full && !sw->scroll && !sw->dirty) return;
    for (unsigned n=0;n<256;n++) render_line[n]=intensity_to_color((uint8_t)n);
#ifdef CH1_STREAM
    if (!sw->palette_ready) {
        lcd_index_palette(render_line,sw->palette);
        sw->palette_ready=true;
    }
#endif
    /* Render newest first. An active interval may change without scrolling.
     * Rows before the last painted head are immutable until overwritten.
     * Only compare with those rows, never with a re-used slot. */
    unsigned y=0;
    unsigned advanced=w->events-sw->drawn_events;
    for (unsigned i=0;i<w->count && y<height;i++) {
        unsigned idx=(w->head+WF_N-i)%WF_N;
        const wf_interval_t *r=&w->row[idx];
        /* Shift in pixel steps on the running clock, independently of
         * how many spectra were merged into this interval. */
        unsigned end=wf_row_end(w,r,height);
        if (end>height) end=height;
        if (!full && !sw->scroll && i && y>=2u+font_small.height) break;
        unsigned old=sw->shown[y];
        bool equal=!full && y>=2u+font_small.height && end+12<height &&
                   old<WF_N && (w->head+WF_N-old)%WF_N>advanced;
        for (unsigned k=y;equal && k<end;k++) equal=sw->shown[k]==old;
        if (equal) equal=r->kind==w->row[old].kind && (r->kind!=WF_DATA ||
                         !memcmp(pixels[old],pixels[idx],SPEC_W));
        memset(sw->shown+y,idx,end-y);
        if (!equal) {
            if (r->kind!=WF_DATA) {
                /* Gaps and unanalysed records are distinct from quiet black. */
                lcd_fill_rect(0,SCOPE_TOP+y,SPEC_W,end-y,
                              r->kind==WF_GAP?RGB565(60,12,30):RGB565(44,44,44));
            } else {
#ifdef CH1_STREAM
                lcd_index_rows(SCOPE_TOP+y,end-y,pixels[idx],render_line,sw->palette);
#else
                for (unsigned x=0;x<SPEC_W;x++)
                    render_line[x]=intensity_to_color(pixels[idx][x]);
                for (unsigned line=y;line<end;line++)
                    lcd_blit_rect(0,SCOPE_TOP+line,SPEC_W,1,render_line);
#endif
            }
        }
        y=end;
    }
    if (!full && !sw->scroll && y<2u+font_small.height)
        lcd_fill_rect(0,SCOPE_TOP+y,SPEC_W,2u+font_small.height-y,palette_theme->background);
    if ((full || sw->scroll) && y<height) {
        memset(sw->shown+y,255,height-y);
        lcd_fill_rect(0,SCOPE_TOP+y,SPEC_W,height-y,palette_theme->background);
    }
    font_draw_string(4,SCOPE_TOP+2,"WFALL LIVE CH1",palette_theme->text_primary,palette_theme->background,&font_small);
    if (full || sw->scroll)
        draw_fft_axis_labels(SCOPE_TOP+height,fs,cfg->zoom_start_bin,cfg->zoom_end_bin);
    lcd_dma_drain();
    sw->valid=true;
    sw->top=SCOPE_TOP;
    sw->bottom=height;
    sw->drawn_events=w->events;
    sw->dirty=sw->scroll=false;
    uint32_t cost=DWT->CYCCNT-start;
    if (cost>display_stats.water_max) display_stats.water_max=cost;
}
#else
void draw_waterfall_screen(void)
{
    const theme_t *palette_theme=theme_get();
    const fft_config_t *cfg = fft_get_config();

    int16_t *sbuf = fft_get_sample_buf();
    if (!sbuf) return;  /* FFT not initialized */
    uint16_t nsamp = 0;
    float fs = 0.0f;
    fft_src_t src = fft_prepare_input(sbuf, &nsamp, &fs);
    if (src == FFT_SRC_NONE || nsamp == 0) {
        lcd_fill_rect(0, SCOPE_TOP, LCD_WIDTH, SCOPE_H, palette_theme->background);
        font_draw_string(4, SCOPE_TOP + 2, "WFALL: waiting for capture",
                         palette_theme->text_secondary, palette_theme->background, &font_small);
        return;
    }
    bool live = (src == FFT_SRC_LIVE);
    fft_view_process(sbuf, nsamp);

    /* Resolve the history buffer out of the FFT's pool tenancy. Returns NULL
     * if FFT no longer owns the pool, in which case there is nothing valid to
     * draw into — bail rather than scribble over another owner's data. This is
     * a stricter check than the fft_get_sample_buf() guard above, which only
     * proves the FFT was initialised at some point. */
    uint8_t *wf_pool = shared_mem_get(SHMEM_OWNER_FFT);
    if (!wf_pool) return;
    uint8_t (*waterfall_buf)[WATERFALL_COLS] =
        (uint8_t (*)[WATERFALL_COLS])(wf_pool + SHMEM_FFT_WATERFALL_OFFSET);

    /* shared_mem_acquire() zeroes the pool whenever the owner changes, so a
     * round trip through screenshot/persistence wipes the history. Detect that
     * and restart from row 0 instead of scrolling through a zeroed tail.
     *
     * Refill with 0xFF rather than leaving the pool's zeros: intensity 0 maps
     * to the top of the ramp (red = at the display reference), so zeroed rows
     * would render as maximum signal. 0xFF is the other end of the ramp
     * (black = reference - db_range = the noise floor), which is what "no data
     * yet" should look like. Bench 2026-08-13: with the zero fill, entering
     * WFALL painted the whole plot red and the history grew downward
     * through it. */
    uint32_t pool_generation=shared_mem_transition_count();
    if (pool_generation != waterfall_pool_generation) {
        waterfall_pool_generation = pool_generation;
        waterfall_row_idx = 0;
        memset(waterfall_buf, 0xFF, SHMEM_FFT_WATERFALL_SIZE);
    }

    const float *draw_data = (fft_result.avg_db != NULL)
                             ? fft_result.avg_db : fft_result.level_db;

    uint16_t zoom_start = cfg->zoom_start_bin;
    uint16_t zoom_end = cfg->zoom_end_bin;
    uint16_t zoom_span = zoom_end - zoom_start;
    if (zoom_span == 0) zoom_span = 1;

    uint16_t x;
    uint8_t newest_row;
    float ref_db = fft_display_ref(cfg, draw_data, zoom_start, zoom_end);

    for (x = 0; x < WATERFALL_COLS; x++) {
        uint16_t bin = zoom_start + (uint16_t)((uint32_t)x * zoom_span / WATERFALL_COLS);
        if (bin >= FFT_BINS) bin = FFT_BINS - 1;
        float db = draw_data[bin];
        float normalized = (ref_db - db) / cfg->db_range;
        if (normalized < 0.0f) normalized = 0.0f;
        if (normalized > 1.0f) normalized = 1.0f;
        waterfall_buf[waterfall_row_idx][x] = (uint8_t)(normalized * 255.0f);
    }

    newest_row = waterfall_row_idx;
    waterfall_row_idx = (uint8_t)((waterfall_row_idx + 1) % WATERFALL_ROWS);

    /* ── Blit ───────────────────────────────────────────────────────
     *
     * This used to clear the whole plot and then draw every pixel column as
     * its own 1 x row_height lcd_fill_rect: 20,481 fill_rects and therefore
     * 20,481 lcd_set_window() calls per frame, each one 3 commands + 8 byte
     * writes with a bus delay after every single one — ~225,000 delayed bus
     * transactions to paint 61,440 pixels. Bench 2026-08-13: the plot
     * visibly rastered left-to-right, top-to-bottom over seconds.
     *
     * Each history row is converted once and submitted as clipped strips
     * so the DMA and CPU paths both update the LCD shadow, with the same
     * pixels at the same
     * coordinates.
     *
     * One window for the WHOLE block would cost 2 set_windows instead of 65,
     * but the window is global driver state and vInputTask runs at priority 4
     * against the display task's 1: its power-off countdown overlay
     * (input_handler.c) calls lcd_fill_rect() and so re-points the window
     * from under a stream in progress. Per-row windows bound that to one
     * corrupted row for one frame — the same blast radius the per-column
     * version had — for ~700 extra bus transactions out of 66,000.
     *
     * The clear is gone too: the block covers every pixel it draws over, so
     * the only part of the plot that still needs clearing is the residual
     * strip left when SCOPE_H is not a multiple of WATERFALL_ROWS (0 px
     * at the current 168/56 and slice 1's 192/64; 14 at the old 206/64). That halves the pixel writes as well.
     *
     * Why not scroll-and-append, which would be O(1 row)? The history
     * scrolls by exactly one row per frame, so 63 of 64 rows are unchanged
     * in CONTENT — but they all MOVE, and with no framebuffer on this side
     * of the bus there is nothing to shift; the ST7789's own vertical
     * scroll works on panel rows, which MADCTL = 0xA0 (MV = 1) maps to
     * screen COLUMNS, i.e. it would scroll the waterfall sideways. An
     * O(1)-per-frame waterfall needs either a RAM framebuffer (the shared
     * pool is already spoken for by the FFT here) or a different history
     * layout that lets the newest row wrap in place instead of the image
     * scrolling — which changes what is drawn, so it is a design decision,
     * not a speedup. */
    uint16_t row_height = SCOPE_H / WATERFALL_ROWS;
    if (row_height < 1) row_height = 1;

    uint16_t rows_drawn = WATERFALL_ROWS;
    if ((uint32_t)rows_drawn * row_height > (uint32_t)SCOPE_H)
        rows_drawn = (uint16_t)(SCOPE_H / row_height);
    uint16_t block_h = (uint16_t)(rows_drawn * row_height);

    if (block_h < SCOPE_H)
        lcd_fill_rect(0, (uint16_t)(SCOPE_TOP + block_h), LCD_WIDTH,
                      (uint16_t)(SCOPE_H - block_h), palette_theme->background);

    uint16_t r;
    for (r = 0; r < rows_drawn; r++) {
        const uint8_t *src =
            waterfall_buf[(newest_row + WATERFALL_ROWS - r) % WATERFALL_ROWS];
        for (x = 0; x < WATERFALL_COLS; x++)
            waterfall_line[x] = intensity_to_color(src[x]);

        for (unsigned rep=0;rep<row_height;rep++)
            lcd_blit_rect(0,(uint16_t)(SCOPE_TOP+r*row_height+rep),
                          WATERFALL_COLS,1,waterfall_line);
    }

    /* Say which signal built this history. A waterfall of a compiled-in test
     * tone looks exactly like a waterfall of a probe. */
    if (live)
        font_draw_string(4, SCOPE_TOP + 2, "WFALL LIVE CH1",
                         palette_theme->text_primary, palette_theme->text_primary, &font_small);
    else
        font_draw_string(4, SCOPE_TOP + 2, "WFALL DEMO SIGNAL",
                         palette_theme->highlight, palette_theme->highlight, &font_small);
    draw_fft_axis_labels(SCOPE_TOP + SCOPE_H, fs, zoom_start, zoom_end);
}
#endif

#endif /* FEATURE_FFT */

/*
 * Throttled badge refresh, called from the display task (main.c) at a low
 * fixed rate -- NOT from the capture-rate compositor (see the 2026-08-14
 * warning in scope_ui_draw_waveform_area). Same code a full repaint runs, so
 * the badges show what a repaint would; the caller gates on a new committed
 * frame so a settled screen is not re-measured.
 */
void scope_ui_strip_refresh(void)
{
    draw_strip(scope_state_get(), theme_get());
}
