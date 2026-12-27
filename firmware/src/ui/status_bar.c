/*
 * OpenScope 2C53T - Status Bar and Splash Screen UI
 */

#include "scope_geom.h"
#include "scope_layout.h"
#include "ui.h"
#include "presenter.h"
#include "lcd.h"
#include "font.h"
#include "theme.h"
#include "scope_state.h"
#include "scope_cal.h"
#include "scope_timebase.h"
#include "scope_softkey.h"
#include "signal_gen.h"
#ifdef AWG
#include "awg_output.h"
#endif
#include "fpga.h"
#include "battery.h"
#include "power.h"
#include "at32f403a_407.h"
#include <stdio.h>

/* Track whether status bar has been drawn once (first draw needs full clear) */
static uint8_t status_bar_drawn = 0;

/* The scope's readout, in the top bar since the softkey bar took the bottom
 * edge (softkey UI P2, 2026-12-15): CH1 and CH2 volts/div + coupling, the
 * timebase, the trigger mode and edge. Four fixed boxes, each painted opaque
 * so a shorter string never leaves the tail of a longer one. The selected
 * channel (the one the arrows and its menu act on) is underlined in its own
 * colour. The channel number is a badge -- a dark digit on the channel's
 * colour -- because "1:637mV" read as a decimal number on the first image.
 *
 * Every label is DERIVED, as it was in the bottom bar: volts/div from the
 * bench-measured gain (scope_cal.h; uncalibrated ranges read "--", provisional
 * ones carry '~'), the timebase from the measured sample rate and this
 * renderer's 32 samples per division (scope_timebase.h). */
#define SB_Y      2
#define SB_CH1_X  2
#define SB_CH2_X  86
#define SB_BOX_W  82        /* badge + widest tag, "~12.52V AC" */
#define SB_BADGE_W 10
#define SB_H_X    170
#define SB_H_W    57        /* "H:64.00ms" is 56 px */
#define SB_TRIG_X 227
#define SB_TRIG_W 49        /* state ("Ready" is 33 px) + slope */
#define SB_SLOPE_W 15       /* "2v" is 14 px */
#define SB_GEN_X  277       /* a badge wide; the battery starts at 287 */

static void scope_status_draw(void)
{
    const theme_t *th = theme_get();
    const scope_state_t *ss = scope_state_get();
    const uint16_t bg = th->status_bar_bg;
    char buf[24];

#ifdef FEATURE_FFT
    if (scope_view == SCOPE_VIEW_FFT || scope_view == SCOPE_VIEW_SPLIT ||
        scope_view == SCOPE_VIEW_WATERFALL) {
        static const char *const win_names[] = { "Rect", "Hann", "Hamm", "BHar", "Flat" };
        const fft_config_t *cfg = fft_get_config();
        font_draw_string_box(SB_CH1_X, SB_Y, SB_BOX_W, "FFT 4096pt", th->ch1, bg,
                             &font_small, FONT_ALIGN_LEFT);
        snprintf(buf, sizeof(buf), "%s%s%s",
                 (cfg && cfg->window < FFT_WINDOW_COUNT) ? win_names[cfg->window] : "?",
                 (cfg && cfg->avg_count > 0) ? " AVG" : "",
                 (cfg && cfg->max_hold) ? " MH" : "");
        font_draw_string_box(SB_CH2_X, SB_Y, SB_BOX_W, buf, th->success, bg,
                             &font_small, FONT_ALIGN_LEFT);
    } else
#endif
    {
        for (uint8_t ch = 0; ch < 2; ch++) {
            const channel_state_t *c = ch ? &ss->ch2 : &ss->ch1;
            const uint16_t x = ch ? SB_CH2_X : SB_CH1_X;
            const uint16_t col = c->enabled ? (ch ? th->ch2 : th->ch1) : th->text_secondary;
            const char num[2] = { (char)('1' + ch), '\0' };
            font_draw_string_box(x, SB_Y, SB_BADGE_W, num, th->background, col,
                                 &font_small, FONT_ALIGN_CENTER);
            lcd_fill_rect(x + SB_BADGE_W, SB_Y, 2, font_small.height, bg);
            if (c->enabled) {
                char vd[12];
                scope_cal_range_label((uint8_t)(ch + 1u), c->vdiv_idx, vd, sizeof(vd));
                snprintf(buf, sizeof(buf), "%s %s", vd, coupling_labels[c->coupling]);
            } else {
                snprintf(buf, sizeof(buf), "off");
            }
            font_draw_string_box(x + SB_BADGE_W + 2, SB_Y, SB_BOX_W - SB_BADGE_W - 2, buf,
                                 col, bg, &font_small, FONT_ALIGN_LEFT);
            /* Selection: 2 px under the tag (rows 14-15 of the 16 px bar). */
            lcd_fill_rect(x, SB_Y + font_small.height, SB_BOX_W, 2,
                          (active_channel == ch) ? col : bg);
        }
    }

    char tb[12];
#ifdef DISPLAY_PIPELINE
    scope_timebase_label(display_timebase(), tb, sizeof(tb));
#else
    scope_timebase_label(ss->timebase_idx, tb, sizeof(tb));
#endif
    snprintf(buf, sizeof(buf), "H:%s", tb);
    font_draw_string_box(SB_H_X, SB_Y, SB_H_W, buf, th->text_primary, bg,
                         &font_small, FONT_ALIGN_LEFT);

    /* Trigger: what it is DOING (F05: this used to be fixed text per mode,
     * "Trig'd" in NORMAL with nothing connected), then the source and edge
     * in the source channel's colour. The mode itself is on the softkey bar
     * ("Trigger Auto >"). */
    {
        const char *st;
        uint16_t sc;
        if (!ss->running) {
            st = "STOP";  sc = th->warning;
        } else {
            switch (fpga_acq_trigger_state()) {
            case FPGA_TRIG_ST_TRIGD: st = "Trig'd"; sc = th->success;        break;
            case FPGA_TRIG_ST_WAIT:  st = "Wait";   sc = th->highlight;      break;
            case FPGA_TRIG_ST_ARMED: st = "Ready";  sc = th->highlight;      break;
            case FPGA_TRIG_ST_DONE:  st = "Done";   sc = th->success;        break;
            case FPGA_TRIG_ST_AUTO:
            default:                 st = "Auto";   sc = th->text_secondary; break;
            }
        }
        font_draw_string_box(SB_TRIG_X, SB_Y, SB_TRIG_W - SB_SLOPE_W, st, sc, bg,
                             &font_small, FONT_ALIGN_LEFT);
        const bool src2 = (ss->trigger.source == TRIG_SRC_CH2);
        snprintf(buf, sizeof(buf), "%c%c", src2 ? '2' : '1',
                 ss->trigger.edge == TRIG_RISING ? '^' : 'v');
        font_draw_string_box(SB_TRIG_X + SB_TRIG_W - SB_SLOPE_W, SB_Y, SB_SLOPE_W, buf,
                             src2 ? th->ch2 : th->ch1, bg, &font_small, FONT_ALIGN_RIGHT);
    }
}

/* The generator keeps playing when you leave its screen, so every screen says
 * when it is on: "GEN", as on the jack, or just "G" in the scope's full row. */
void draw_gen_sign(void)
{
    const theme_t *th = theme_get();
    bool on = siggen_get_config()->output_enabled;
#ifdef AWG
    on |= aw_busy() && aw_live.state!=AW_FAULT;
#endif
#if defined(RESIDENT) && defined(CH1_STREAM) && !defined(SDR_GUEST)
    on |= gen_fsk_active();
#endif
    const bool scope = (current_mode == MODE_OSCILLOSCOPE);
    font_draw_string_box(scope ? SB_GEN_X : 200, SB_Y, scope ? SB_BADGE_W : 26,
                         !on ? "" : scope ? "G" : "GEN", th->background,
                         on ? th->highlight : th->status_bar_bg,
                         &font_small, FONT_ALIGN_CENTER);
}

/* Draw the top status bar */
void draw_status_bar(void)
{
    const theme_t *th = theme_get();

    /* Full clear only on first draw or mode change */
    if (!status_bar_drawn) {
        lcd_fill_rect(0, 0, LCD_WIDTH, 16, th->status_bar_bg);
        if (current_mode == MODE_OSCILLOSCOPE) {
            scope_status_draw();            /* the scope's readout owns this row */
        } else {
            font_draw_string(4, 2, "OpenScope", th->highlight, th->status_bar_bg, &font_small);
        }
        status_bar_drawn = 1;
    }

    /* Mode indicator (pad to fixed width to overwrite old text). Not in the
     * scope: its readout is unmistakably a scope, and needs the row. */
    if (current_mode != MODE_OSCILLOSCOPE) {
        const char *mode_names[] = { "SCOPE ", "METER ", "SIGGEN", "SETUP " };
        font_draw_string(120, 2, mode_names[current_mode],
                         th->success, th->status_bar_bg, &font_small);
    }

    /* Scope uses the whole row. Other instruments have 93 px after GEN. */
    battery_info_t bat = battery_info();
    uint16_t bg = th->status_bar_bg;
    uint16_t color = !bat.mv ? th->text_secondary :
                     bat.pct <= 15 ? th->warning :
                     bat.pct <= 30 ? th->highlight : th->success;
    char label[8];
    if (battery_is_critical()) {
        color = (uptime_seconds & 1) ? th->warning : bg;
        snprintf(label, sizeof(label), "LOW");
    } else if (battery_is_charging() && (!battery_full_mv || !bat.mv)) {
        color = th->success;
        snprintf(label, sizeof(label), "CHG");
    } else if (!bat.mv) {
        snprintf(label, sizeof(label), "--");
    } else {
        snprintf(label, sizeof(label), "%u%%", bat.pct);
    }
    unsigned x=287;
#if defined(CH1_STREAM) && !defined(SDR_GUEST)
    if (current_mode!=MODE_OSCILLOSCOPE) {
        battery_runtime_t run=battery_runtime();
        char time[12]="";
        if (run.state==RUN_ESTIMATE && run.minutes && !bat.usb && bat.state==BAT_IDLE && !bat.low) {
            if (run.minutes>=6000)
                snprintf(time,sizeof time,"%uh",run.minutes/60);
            else
                snprintf(time,sizeof time,"%uh%02umin",run.minutes/60,run.minutes%60);
            x=227;
        }
        /* Erase both the previous time and the old underline when the
         * percentage moves back to the right on USB or a trend reset. */
        unsigned time_x=x==227 ? 260 : 227;
        font_draw_string_box(time_x, SB_Y, 60, time,
                             th->text_primary,bg,&font_small,FONT_ALIGN_CENTER);
        lcd_fill_rect(time_x,15,60,1,bg);
    }
#endif
    font_draw_string_box(x, SB_Y, 33, label, color, bg, &font_small, FONT_ALIGN_CENTER);
    lcd_fill_rect(x+2, 15, 29, 1, bg);
    if (bat.pct) lcd_fill_rect(x+2, 15, (battery_fill(bat.pct) * 29 + 50) / 100, 1,
                               battery_is_charging() ? th->highlight : color);
    draw_gen_sign();

    if (battery_shutdown_due()) {
        lcd_fill_rect(40, 80, 240, 80, 0x0000);
        font_draw_string_center(160, 95, "Battery Critical",
                                th->warning, 0x0000, &font_large);
        font_draw_string_center(160, 130, "Shutting down...",
                                th->text_secondary, 0x0000, &font_medium);
        /* Brief delay so user can see the message */
        for (volatile uint32_t d = 0; d < 100000000; d++);
        power_off();             /* PC9 LOW, then reset (power.h) */
    }
}

/* Force full redraw on next status bar update (call on theme/mode change) */
void status_bar_invalidate(void)
{
    status_bar_drawn = 0;
}

/* Draw the bottom info bar */
void draw_info_bar(void)
{
    const theme_t *th = theme_get();
    /* The meter's bottom edge is its softkey bar (softkey UI P1). */
    if (current_mode == MODE_MULTIMETER) {
        meter_softkeys_draw();
        return;
    }
    /* The scope's too (P2): the readout that used to sit here is in the top
     * bar now, so both are repainted together whenever either changes. */
    if (current_mode == MODE_OSCILLOSCOPE) {
        if (scope_bars_shown())
            scope_softkeys_draw();
        else                            /* the spare rows under the tall plot */
            lcd_fill_rect(0, SCOPE_PLOT_BOT_TALL, LCD_WIDTH,
                          LCD_HEIGHT - SCOPE_PLOT_BOT_TALL, th->background);
        scope_status_draw();
        return;
    }
    lcd_fill_rect(0, LCD_HEIGHT - 16, LCD_WIDTH, 16, th->status_bar_bg);

    uint16_t ib = th->status_bar_bg;
    switch (current_mode) {
    case MODE_SIGNAL_GEN:
        draw_siggen_hints();
        break;
    case MODE_SETTINGS:
        font_draw_string(4, LCD_HEIGHT - 14, "MENU/SELECT to navigate",
                         th->text_secondary, ib, &font_small);
        break;
    default:
        break;
    }
}

/* Boot splash.
 *
 * If a generated splash_image.h exists (see scripts/generate_splash.py — any
 * PNG/JPG dropped at firmware/assets/splash.png, letterboxed to 320x240 and
 * RLE-compressed at build-prep time), draw that. Otherwise fall back to the
 * original text splash, so the build never depends on the asset pipeline. */
#if defined(__has_include)
#  if __has_include("splash_image.h")
#    ifdef BOOT_ASSETS
#      include "boot_asset.h"
#      include "splash_packed.h"
#      define SPLASH_IMAGE_H
#    else
#      include "splash_image.h"
#    endif
#  endif
#endif

void draw_splash(void)
{
#ifdef SPLASH_IMAGE_H
    /* Stream the RLE image straight into one full-screen window. Records are
     * (uint8 run, uint16 LE color); runs cross row boundaries freely. */
#ifdef BOOT_ASSETS
    const uint8_t *p=boot_unpack(splash_packed,sizeof splash_packed,SPLASH_BYTES);
    if (!p) return;
    const uint8_t *end=p+SPLASH_BYTES;
    lcd_set_window(0,0,LCD_WIDTH,LCD_HEIGHT);
#else
    lcd_set_window(0, 0, SPLASH_IMAGE_WIDTH, SPLASH_IMAGE_HEIGHT);
    const uint8_t *p   = splash_image_rle;
    const uint8_t *end = splash_image_rle + sizeof(splash_image_rle);
#endif
    while (end-p >= 3) {
        uint8_t  run   = p[0];
        uint16_t color = (uint16_t)(p[1] | ((uint16_t)p[2] << 8));
        p += 3;
        while (run--)
            lcd_write_data(color);
    }
#ifdef BOOT_ASSETS
    shared_mem_release();
#endif
#else
    const theme_t *splash=theme_get();
    lcd_clear(splash->background);

    /* Title - large font, centered */
    font_draw_string_center(LCD_WIDTH / 2, 50, "OpenScope 2C53T",
                            splash->highlight, splash->background, &font_large);

    /* Version */
    font_draw_string_center(LCD_WIDTH / 2, 85, "Custom Firmware v0.1",
                            splash->text_primary, splash->background, &font_medium);

    /* Hardware info */
    font_draw_string_center(LCD_WIDTH / 2, 125, "AT32F403A | FreeRTOS",
                            splash->text_secondary, splash->background, &font_small);
    font_draw_string_center(LCD_WIDTH / 2, 142, "ST7789V 320x240",
                            splash->text_secondary, splash->background, &font_small);

    /* Repo */
    font_draw_string_center(LCD_WIDTH / 2, 190, "github.com/",
                            splash->text_secondary, splash->background, &font_small);
    font_draw_string_center(LCD_WIDTH / 2, 206, "DavidClawson/OpenScope-2C53T",
                            splash->text_secondary, splash->background, &font_small);
#endif
}
