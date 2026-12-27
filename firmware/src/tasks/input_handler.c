/*
 * OpenScope 2C53T - Input Handler
 *
 * All button-to-action mapping logic lives here.
 * The input task feeds debounced snapshots to the gesture dispatcher.
 * Solo actions still use the same path as synthetic taps.
 *
 * Integrated features from 4 agent worktrees:
 *   - Cursor measurement mode (TRIGGER toggles, arrows move cursors)
 *   - Meter sub-modes (LEFT/RIGHT cycle, SELECT resets min/max/avg)
 *   - Signal gen: amplitude stepping, duty cycle, frequency presets
 *   - Math channel, persistence, component tester (settings sub-menus)
 */

#include "../ui/scope_mask.h"
#include "meter_log.h"
#include "input_handler.h"
#ifdef AWG
#include "awg_ui.h"
#include "probe_tool.h"
#endif
#include "instrument_menu.h"
#include "acquire_rate.h"
#include "settings_apps.h"
#include "audio_ui.h"
#include "meter_interlock.h"
#include "stream.h"
#ifdef CAN_LISTEN
#include "can_listen.h"
#endif
#include "presenter.h"
#include "ui.h"
#include "softkey.h"
#include "scope_softkey.h"
#include "scope_strip.h"
#include "lcd.h"
#include "font.h"
#include "scope_state.h"
#include "scope_layout.h"
#include "scope_cal.h"
#include "../ui/scope_timebase.h"
#include "../dsp/trig_pos.h"
#include "../dsp/trig_level.h"
#include "signal_gen.h"
#include "theme.h"
#include "math_channel.h"
#include "component_test.h"
#include "persistence.h"
#include "shared_mem.h"
#ifdef FEATURE_FFT
#include "fft_live.h"
#endif
#include "fpga.h"
#include "meter_autoselect.h"
#include "at32f403a_407.h"
#include "button_scan.h"
#include "settings_store.h"
#include "power.h"
#include "auto_off.h"
#include "usb_debug.h"
#include "task.h"
#include <stdio.h>
#include <string.h>



/* ── Settings persistence hooks ──────────────────────────────────────
 * The input task is the only thing that changes settings, so it is also what
 * decides when they are written. See settings_store.h for the policy; the
 * short version is "debounced settle, plus a flush at deliberate boundaries".
 * The FreeRTOS tick is 1 kHz (configTICK_RATE_HZ), so ticks are milliseconds. */
static uint32_t settings_now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

#ifdef FEATURE_FFT
#include "fft.h"
#include "fft_test_signals.h"
#endif

/* ═══════════════════════════════════════════════════════════════════
 * Oscilloscope settings Left/Right handler
 * ═══════════════════════════════════════════════════════════════════ */

static void channel_cycle_coupling(uint8_t ch, channel_state_t *c, const char *name,
                                   char *pb, size_t n);

static void osc_settings_adjust(int dir)
{
    scope_state_t *ss = scope_state_get();
    switch (settings_sub_selected) {
    case 0: /* CH1 Coupling -- the relay, DC <-> AC; two states, so dir is moot */
        { char t[24]; channel_cycle_coupling(0, &ss->ch1, "CH1", t, sizeof(t)); }
        break;
    case 1: /* CH1 Probe */
        ss->ch1.probe = (probe_t)((ss->ch1.probe + PROBE_COUNT + dir) % PROBE_COUNT);
        break;
    case 2: /* CH1 20M Limit -- no hardware path known; see the menu row */
        ss->ch1.bw_limit = false;
        break;
    case 3: /* CH2 Coupling -- the relay, DC <-> AC; two states, so dir is moot */
        { char t[24]; channel_cycle_coupling(1, &ss->ch2, "CH2", t, sizeof(t)); }
        break;
    case 4: /* CH2 Probe */
        ss->ch2.probe = (probe_t)((ss->ch2.probe + PROBE_COUNT + dir) % PROBE_COUNT);
        break;
    case 5: /* CH2 20M Limit -- no hardware path known; see the menu row */
        ss->ch2.bw_limit = false;
        break;
    case 6: /* Trigger Mode */
        ss->trigger.mode = (trigger_mode_t)((ss->trigger.mode + TRIG_COUNT + dir) % TRIG_COUNT);
        break;
    case 7: /* Trigger Edge */
        ss->trigger.edge = (trigger_edge_t)((ss->trigger.edge + TRIG_EDGE_COUNT + dir) % TRIG_EDGE_COUNT);
        break;
    case 8: /* Softkeys: Always / Auto-hide / Off (scope_layout.h) */
        scope_bars_mode_set((scope_bars_mode_t)((scope_bars_mode_get() + SCOPE_BARS_MODE_COUNT + dir)
                                                % SCOPE_BARS_MODE_COUNT));
        break;
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Settings OK handler
 * ═══════════════════════════════════════════════════════════════════ */

void input_handle_settings_ok(void)
{
    scope_state_t *ss = scope_state_get();

    if (settings_depth == 0) {
        switch (settings_selected) {
        case SET_OSC: /* Oscilloscope Settings -- enter sub-menu */
            settings_depth = 1;
            settings_sub_selected = 0;
            break;
        case SET_INTERLOCK:
#ifdef CH1_STREAM
            settings_depth=INTERLOCK_MENU;
            settings_sub_selected=0;
#endif
            break;
        case SET_SOUND:
            settings_depth=SOUND_MENU;
            settings_sub_selected=0;
            break;
        case SET_SHUTDOWN: /* Auto Shutdown -- cycle Off/5/10/15/30/60 min */
            auto_off_step(1);
            break;
        case SET_THEME: /* Display Mode -- cycle theme */
            theme_cycle();
            break;
        case SET_MATH: /* Math Channel -- enter math sub-menu */
            settings_depth = 3;
            settings_sub_selected = 0;
            break;
        case SET_COMPONENT: /* Component Tester -- enter component test screen */
            settings_depth = 4;
            comp_test_init();
            break;
        case SET_BODE: /* Bode Plot -- enter bode screen */
            settings_depth = 6;
            break;
        case SET_STARTUP: /* Startup on Boot -- cycle target mode */
            startup_mode_adjust(1);
            break;
        case SET_ABOUT: /* About -- display info screen */
            settings_depth = 2;
            break;
        case SET_SPI: /* FPGA SPI Scanner -- brute-force activation sweep */
            {
                extern void fpga_scanner_run(void);
                fpga_scanner_run();
            }
            break;
#ifdef CH1_STREAM
#ifdef CAN_LISTEN
        case SET_CAN:
            cl_enter();
            break;
#endif
        case SET_STREAM:
            stream_enter();
            break;
#endif
#ifdef DISPLAY_PIPELINE
        case SET_RENDER:
            display_change_profile();
            break;
#endif
        case SET_UPDATE: /* Firmware Update -- reboot into DFU bootloader */
            {
                extern void dfu_request_reboot(void);
                /* Deliberate boundary: we are about to reboot, so anything
                 * still inside the settle window would be lost. */
                (void)settings_store_flush(settings_now_ms());
                save_audio(true);
                audio_shutdown(false);
                dfu_request_reboot();
            }
            break;
        case SET_FLIGHT:
        case SET_TEAPOT:
            settings_app_open(settings_selected == SET_FLIGHT ? DEPTH_FLIGHT : DEPTH_TEAPOT);
            break;
        default:
            break;
        }
    } else if (settings_depth == 1) {
        /* Oscilloscope settings sub-menu */
        switch (settings_sub_selected) {
        /* Coupling through the relay, as on the CH1/CH2 buttons; the popup
         * text is discarded here -- the menu redraw shows the label, which
         * only changes when the relay did. */
        case 0: { char t[24]; channel_cycle_coupling(0, &ss->ch1, "CH1", t, sizeof(t)); } break;
        case 1: scope_cycle_probe(&ss->ch1); break;
        /* 20M limit: refused. Its only consumer was an unobeyed USART bit,
         * so it was label-only in every build (EXP-70 audit). */
        case 2: ss->ch1.bw_limit = false; break;
        case 3: { char t[24]; channel_cycle_coupling(1, &ss->ch2, "CH2", t, sizeof(t)); } break;
        case 4: scope_cycle_probe(&ss->ch2); break;
        case 5: ss->ch2.bw_limit = false; break;
        case 6: scope_cycle_trigger_mode(ss); break;
        case 7: scope_cycle_trigger_edge(ss); break;
        case 8: osc_settings_adjust(1); break;
        default: break;
        }
    } else if (settings_depth == 2) {
        /* About screen -- OK goes back */
        settings_depth = 0;
    } else if (settings_depth == 3) {
        /* Math channel sub-menu */
        if (settings_sub_selected == 0) {
            /* Math Channel: cycle Off -> A+B -> A-B -> A*B -> ... -> Off */
            if (!math_enabled) {
                math_enabled = true;
                math_op = 0;
            } else if (math_op < MATH_COUNT - 1) {
                math_op++;
            } else {
                math_enabled = false;
                math_op = 0;
            }
        } else if (settings_sub_selected == 1) {
#ifdef DISPLAY_PIPELINE
            display_trace=(display_trace+1)%3;
            persist_enabled=display_trace==TRACE_PERSIST;
#else
            /* Persistence: toggle on/off with pool lifecycle */
            persist_enabled = !persist_enabled;
            if (persist_enabled) {
                /* Persistence needs the pool — evicts FFT if active */
                if (fft_is_initialized())
                    fft_deinit();
                persist_init();
                persist_set_mode(PERSIST_MEDIUM);
            } else {
                persist_deinit();
            }
#endif
        } else if (settings_sub_selected == 2) {
            /* Back */
            settings_depth = 0;
        }
    } else if (settings_depth == 4) {
        /* Component tester: OK = enter resistor calculator */
        settings_depth = 5;
        resistor_calc_init();
    } else if (settings_depth == 5) {
        /* Resistor calculator: OK = back to component tester */
        settings_depth = 4;
    } else if (settings_depth == 6) {
        /* Bode plot: OK = back to settings */
        settings_depth = 0;
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Helper: send a display command
 * ═══════════════════════════════════════════════════════════════════ */

static void send_cmd(QueueHandle_t q, uint8_t cmd)
{
    xQueueSend(q, &cmd, 0);
}

volatile bool scope_trig_level_focus = false;
volatile bool scope_hpos_focus = false;
/* The Arrows key's "Mask tol" stage, offered only while a mask exists:
 * UP/DOWN = vertical tolerance, LEFT/RIGHT = horizontal. (Stop-on-fail is
 * a step of Measure > Mask since 2026-12-16.) */
volatile bool scope_mask_focus = false;

/* Helper: show popup and send redraw */
static void popup_and_redraw(QueueHandle_t q, const char *text)
{
    scope_show_popup(text);
    uint8_t cmd = DCMD_REDRAW_ALL;
    send_cmd(q, cmd);
}

/* Arrows > Position: move the trigger one step. The popup gives the time from
 * the trigger to the middle of the screen; the marker at the top shows where
 * the trigger actually landed. Off the screen only with our own FPGA design. */
static void trig_position_move(int dir, char *pb, size_t n)
{
    scope_trig_x_set(trig_pos_step(scope_trig_x(), dir, fpga_acq_pos_supported()));
    trig_pos_label(scope_trig_x(), scope_timebase_seconds_per_sample(scope_state_get()->timebase_idx),
                   pb, (uint32_t)n);
}

/* CH1/CH2: DC <-> AC on the real relay. The label changes only if the relay
 * did (fpga_apply_coupling verifies by readback), so the popup and the info
 * bar can no longer say "AC" over a DC-coupled input -- which they did, on
 * every build, until 2026-10-03. GND is out of the cycle: no hardware ground
 * path is known, and a GND label over a live input would be the same lie. */
static void channel_cycle_coupling(uint8_t ch, channel_state_t *c, const char *name,
                                   char *pb, size_t n)
{
    coupling_t next = (c->coupling == COUPLING_DC) ? COUPLING_AC : COUPLING_DC;
    if (fpga_apply_coupling(ch, (uint8_t)next)) {
        c->coupling = next;
        snprintf(pb, n, "%s %s", name, coupling_labels[next]);
    } else {
        snprintf(pb, n, "%s %s NOT SET", name, coupling_labels[next]);
    }
}

/* ── Mask pass/fail from the buttons (docs/specs/scope/mask-pass-fail.md) ──
 *
 * Every change is a request the acquisition task applies (scope_mask.h). The
 * popup reports what the mask says AFTER the acknowledgement -- the applied
 * tolerance, not the one asked for -- and says NOT SET when no ack arrives
 * (the inert-controls lesson: report the wire, not the setter's intent).
 * The wait is bounded at ~100 ms; the acquisition loop services requests
 * every poll (~30 ms). */
/* Teach, clear and stop-on-fail only: rare presses, whose popup and next
 * state depend on the request having been applied. The acquisition task can
 * sleep fill + 100 ms after a handover (~180 ms at 12.5 kS/s), longer than
 * the 100 ms this used to wait, so a late ack read as "NOT SET" and the next
 * press decided from the old state; 600 ms covers the calibrated timebases
 * (2026-12-16). The tolerance keys post without blocking (mask_adjust_tol). */
static bool mask_req(scope_mask_req_t k, uint8_t a, uint8_t b, uint16_t n)
{
    uint32_t seq = scope_mask_post(k, a, b, n);
    for (int i = 0; i < 120; i++) {
        if (scope_mask_acked(seq)) return true;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return false;
}

static bool mask_focus_active(void)
{
    if (scope_mask_focus && scope_mask_state() == MASK_PF_EMPTY)
        scope_mask_focus = false;          /* mask cleared under us */
    return scope_mask_focus;
}

/* tol_v steps of 2 counts (1/16 division), tol_h steps of 1 sample. The
 * popup shows the tolerance the mask reports after the ack. */
/* Consecutive presses build on the request still in flight, not on the
 * applied value (2026-10-06). The acquisition task can sleep fill + 100 ms
 * after a handover -- longer than mask_req's 100 ms wait -- so a second press
 * read the old tolerance and re-asked for the same step (mask_bench H: two
 * UPs from 8 landed on 10, 2 of 3 runs). The mailbox keeps only the newest
 * request, so posting on top of a pending one is exactly right. */
static uint32_t tol_pending_seq;
static uint8_t  tol_pending_v, tol_pending_h;

static void mask_adjust_tol(int dv, int dh, char *pb, size_t n)
{
    scope_mask_summary_t m;
    scope_mask_summary(&m);
    int base_v = m.tol_v, base_h = m.tol_h;
    if (tol_pending_seq && !scope_mask_acked(tol_pending_seq)) {
        base_v = tol_pending_v;
        base_h = tol_pending_h;
    }
    int v = base_v + dv, h = base_h + dh;
    if (v < 0) v = 0;
    if (v > 64) v = 64;
    if (h < 0) h = 0;
    if (h > (int)MASK_PF_HMAX) h = (int)MASK_PF_HMAX;
    tol_pending_v = (uint8_t)v;
    tol_pending_h = (uint8_t)h;
    tol_pending_seq = scope_mask_post(SCOPE_MASK_REQ_TOL, (uint8_t)v, (uint8_t)h, 0);
    for (int i = 0; i < 20 && !scope_mask_acked(tol_pending_seq); i++)
        vTaskDelay(pdMS_TO_TICKS(5));
    if (!scope_mask_acked(tol_pending_seq)) {
        /* Not lost: the acquisition task applies it on its next poll. */
        snprintf(pb, n, "Mask V%u H%u ...", (unsigned)v, (unsigned)h);
        return;
    }
    scope_mask_summary(&m);
    snprintf(pb, n, "Mask V%u H%u", (unsigned)m.tol_v, (unsigned)m.tol_h);
}

/* Only the explicit Teach action starts a new mask. */
static void mask_teach_message(char *pb, size_t n)
{
    if (scope_mask_state()==MASK_PF_EMPTY) {
        if (!mask_req(SCOPE_MASK_REQ_TEACH, 0, 1u, 0)) {
            snprintf(pb, n, "MASK: NOT SET");
        } else if (scope_mask_teach_refusal() != NULL) {
            /* The refusals a user can cause, in words that fit 24 chars. */
            const char *why = scope_mask_teach_refusal();
            snprintf(pb, n, "%s", strstr(why, "CH2") ? "MASK: needs CH1 trig" :
                                  strstr(why, "heap") ? "MASK: no memory" :
                                  strstr(why, "channel") ? "MASK: no channel on" :
                                  "MASK: refused");
        } else {
            scope_mask_summary_t m;
            scope_mask_summary(&m);
            snprintf(pb, n, "MASK: teach %u", (unsigned)m.teach_target);
        }
    } else snprintf(pb,n,"Mask busy");
}

/*
 * Direct scope actions
 */
/* Move the trigger source to `src` (0 CH1, 1 CH2): reg 0x06 first, the
 * setting only if the register took it, so the label never claims a source
 * the hardware is not using (the inert-controls lesson). */
static bool trig_source_to(uint8_t src)
{
    scope_state_t *ss = scope_state_get();
    if (fpga_acq_trig_source_get() == src &&
        ss->trigger.source == (src ? TRIG_SRC_CH2 : TRIG_SRC_CH1))
        return true;
    if (!fpga_apply_trigger_source(src))
        return false;
    ss->trigger.source = src ? TRIG_SRC_CH2 : TRIG_SRC_CH1;
    return true;
}

/* Stock 0x0802E202 selects the analog paths on PC2:PC1. With CH1 alone
 * (11) both ADCs see CH1 until we drive 10 for dual input. Apply the
 * pins only once a surviving trigger source is available. */
static bool set_channel_enabled(scope_state_t *ss, unsigned channel)
{
    channel_state_t *c=channel ? &ss->ch2 : &ss->ch1;
    c->enabled=!c->enabled;
    uint8_t mask=scope_channel_mask(ss);
    if (ss->ch1.enabled!=ss->ch2.enabled && !trig_source_to(mask==2)) {
        c->enabled=!c->enabled;
        scope_show_popup("Source NOT SET");
        return false;
    }
    fpga_set_channel_mask(mask);
    return true;
}

/* The level the firmware recorded as written, not a recomputation: report the
 * wire, not the setter's intent. */
static void trig_level_text(bool ok, bool midpoint, char *pb, size_t n)
{
    if (!ok) {
        snprintf(pb, n, "Trig level NOT SET");
        return;
    }
#ifdef CH1_STREAM
    char value[SOFTKEY_VALUE_MAX];
    unsigned ch = scope_trigger_value(value, sizeof value);
    const scope_state_t *ss = scope_state_get();
    bool ac = (ch == 2 ? ss->ch2.coupling : ss->ch1.coupling) == COUPLING_AC;
    snprintf(pb, n, "%sCH%u %s%s", midpoint ? "50% " : "Trig ", ch, ac ? "AC " : "", value);
#else
    const char *what = midpoint ? "Level 50%: " : "Trig level ";
    const unsigned q = (unsigned)fpga_acq_trig_q4_get();
    if (q & 15u)  snprintf(pb, n, "%s%u.%02u", what, q >> 4, (q & 15u) * 100u / 16u);
    else          snprintf(pb, n, "%s%u", what, q >> 4);
#endif
}

/* UP/DOWN on the level: one ADC code a press (an eighth while averaging),
 * one step per repeat. Timing comes from keys.c. */
static void trig_level_key(int dir, char *pb, size_t n)
{
    const uint32_t now = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
    trig_level_run_t single = {0};
    const int32_t q4 = trig_level_step(&single, fpga_acq_trig_q4_get(), dir, fpga_acq_fine_level(), now);
    trig_level_text(fpga_apply_trigger_q4(q4), false, pb, n);
}

/* Level -> 50%: the middle of the trigger SOURCE's record span (reg 0x06,
 * the channel the comparator watches). The comparator fires at (reg 0x08 -
 * 28) in record units (EXP-53/56), so the level asked for is mid + 28. */
static void scope_key_trig_50(void)
{
    const volatile uint8_t *b = fpga_acq_trig_source_get() ? fpga_get_ch2_buf()
                                                           : fpga_get_ch1_buf();
    char pb[24];
    if (!fpga_data_ready() || b == NULL) {
        scope_show_popup("Level 50%: no signal");
        return;
    }
    /* 1/256 counts: an averaged record has fractions, and far less noise. */
    const volatile int8_t *fr = fpga_acq_frac(b);
    int mn = 255 * 256, mx = 0;
    for (uint32_t i = 0; i < FPGA_ADC_BUF_SIZE; i++) {
        const int v = (int)b[i] * 256 + (fr ? fr[i] : 0);
        if (v < mn) mn = v;
        if (v > mx) mx = v;
    }
    if (mx - mn < (fr ? 1 : 8) * 256) {     /* nothing to centre on */
        scope_show_popup("Level 50%: flat signal");
        return;
    }
    int32_t q4 = ((mn + mx) / 2 - (int)FPGA_ADC_OFFSET * 256 + 8) / 16;
    if (!fpga_acq_fine_level()) q4 = (q4 + 8) & ~15;
    const bool ok = fpga_apply_trigger_q4(q4);
    trig_level_text(ok, true, pb, sizeof(pb));
    scope_show_popup(pb);
}

static void teach_mask(void)
{
    char pb[24];
    mask_teach_message(pb, sizeof pb);
    scope_show_popup(pb);
}

#ifdef FEATURE_FFT
static void choose_view(scope_view_t target)
{
#ifdef DISPLAY_PIPELINE
    if (!spectrum_request(SPEC_SET_VIEW+target)) scope_show_popup("Display busy");
#else
    scope_view_t prev_view = scope_view;

    /* Pool lifecycle: claim FFT pool when entering FFT views,
     * release when returning to time-domain */
    if (prev_view == SCOPE_VIEW_TIME && target != SCOPE_VIEW_TIME) {
        /* Entering FFT view — claim pool */
        fft_config_t fft_cfg;
        fft_cfg.window         = FFT_WINDOW_HANNING;
        fft_cfg.sample_rate_hz = 44100.0f;
        fft_cfg.ref_level_db   = 0.0f;
        fft_cfg.db_range       = 80.0f;
        fft_cfg.peak_count     = 4;
        fft_cfg.avg_count      = 0;
        fft_cfg.max_hold       = false;
        fft_cfg.zoom_start_bin = 1;
        fft_cfg.zoom_end_bin   = FFT_BINS - 1;
        fft_init(&fft_cfg);
        if (!fft_get_sample_buf()) { scope_show_popup("FFT memory busy"); return; }
    } else if (prev_view != SCOPE_VIEW_TIME && target == SCOPE_VIEW_TIME) {
        /* Returning to time-domain — release pool */
        fft_deinit();
    }
    scope_view=target;
#endif
}

#endif

/* ═══════════════════════════════════════════════════════════════════
 * Orderly power-off: the POWER hold and the auto power-off end here.
 * ═══════════════════════════════════════════════════════════════════ */

static void claim_overlay(void)
{
#ifdef DISPLAY_PIPELINE
    display_takeover();
#else
    ui_modal_active = true;
#endif
    menu_cancel();
    menu_uncover();
}

static void input_power_off(void) __attribute__((noreturn));
static void input_power_off(void)
{
#ifdef AWG
    if (probe_active()) (void)probe_close();
#endif
    const theme_t *th = theme_get();
    const uint16_t bg = th->status_bar_bg;

    claim_overlay();
    lcd_fill_rect(60, 80, 200, 80, bg);
    font_draw_string_center(160, 110, "Goodbye!",
                            th->success, bg, &font_large);
    audio_shutdown(true);
    vTaskDelay(pdMS_TO_TICKS(500));
    save_audio(true);

    /* Last chance to persist: an orderly power-off is the one place we
     * KNOW the settings are about to stop existing in RAM. Runs behind
     * the "Goodbye!" frame so its SPI2 traffic is invisible to the
     * user, and before the rail drops. */
    (void)settings_store_flush(settings_now_ms());

    /* PC9 LOW, then reset (stock does the same). On battery the rail
     * drops; on USB, where dropping PC9 alone used to hang on this frame,
     * the reset lands on the charge screen. */
    power_off();
}

/* ═══════════════════════════════════════════════════════════════════
 * Auto power-off (util/auto_off.h)
 *
 * The countdown overlay is drawn from this task under ui_modal_active, the
 * same way as the POWER hold countdown below, so the display task cannot
 * paint over it. It is repainted whole once a second, which also heals a
 * frame that slipped past the modal claim.
 * ═══════════════════════════════════════════════════════════════════ */

static bool     s_auto_off_shown;   /* the countdown overlay owns the screen */
static uint32_t s_auto_off_secs;    /* the second last drawn */

static void auto_off_hand_back(QueueHandle_t dq)
{
    s_auto_off_shown = false;
    ui_modal_active = false;
    send_cmd(dq, DCMD_REDRAW_ALL);
}

static void auto_off_draw(uint32_t secs)
{
    const theme_t *th = theme_get();
    const uint16_t bg = th->status_bar_bg;
    char num[8];
    snprintf(num, sizeof(num), "%lu", (unsigned long)secs);
    lcd_fill_rect(60, 80, 200, 80, bg);
    font_draw_string_center(160, 86, "Auto power-off", th->warning, bg, &font_medium);
    font_draw_string_center(160, 108, num, th->text_primary, bg, &font_large);
    font_draw_string_center(160, 142, "Press any key to stay on",
                            th->text_secondary, bg, &font_small);
}

bool input_auto_off_activity(QueueHandle_t dq)
{
    (void)auto_off_kick(settings_now_ms());
    if (!s_auto_off_shown)
        return false;
    auto_off_hand_back(dq);
    return true;
}

void input_auto_off_service(QueueHandle_t dq)
{
    uint32_t left_ms = 0;
    switch (auto_off_check(settings_now_ms(), usb_debug_connected(), &left_ms)) {
    case AUTO_OFF_RUN:
        /* USB plugged in, or the setting changed, during the warning. */
        if (s_auto_off_shown)
            auto_off_hand_back(dq);
        return;

    case AUTO_OFF_WARN: {
        const uint32_t secs = (left_ms + 999u) / 1000u;
        if (!s_auto_off_shown) {
            /* Claim the screen; let a frame already in flight finish. */
            claim_overlay();
            vTaskDelay(pdMS_TO_TICKS(120));
            s_auto_off_shown = true;
            s_auto_off_secs = 0u;
        }
        if (secs != s_auto_off_secs) {
            auto_off_draw(secs);
            s_auto_off_secs = secs;
        }
        return;
    }

    case AUTO_OFF_NOW:
    default:
        input_power_off();
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Main button dispatcher
 * ═══════════════════════════════════════════════════════════════════ */

/* A picker destination is not a device_mode_t. CAN and streaming run
 * their existing exclusive services with the Settings screen underneath. */
#ifdef PAIRED_APPS
#include "fw_loader.h"
volatile unsigned swap_phase;
static uint32_t swap_tick;
static bool swap_released;
#endif
static void enter_destination(unsigned dest)
{
#ifdef PAIRED_APPS
    if (dest==DEST_SDR) {
        if (fw_loader_active() || siggen_get_config()->output_enabled) return;
#ifdef METER_LOG
        if (meter_log_active()) return;
#endif
#if __has_include("meter_interlock.h")
        if (guard_active()) return;
#endif
        enter_destination(DEST_SETTINGS);
        swap_tick=xTaskGetTickCount();
        swap_released=false;
        swap_phase=1;
        menu_open(IM_SWAP);
        return;
    }
#endif
    bool tool=dest==DEST_CAN || dest==DEST_STREAM;
    device_mode_t mode=dest>=DEST_CAN ? MODE_SETTINGS : (device_mode_t)dest;
    if (mode==current_mode && !tool) return;
    meter_autoselect_cancel();
#ifdef CH1_STREAM
    guard_leave();
    meter_submode=gi_restore(meter_submode);
#endif
    meter_picker_cancel();
    scope_bars_hide();
    settings_depth=settings_sub_selected=0;
    (void)settings_store_flush(settings_now_ms());
#ifdef AWG
    if (mode!=MODE_SIGNAL_GEN) aw_leave(mode==MODE_OSCILLOSCOPE);
#endif
    current_mode=mode;
    if (mode==MODE_MULTIMETER) fpga_request_meter_mode(meter_submode);
    else if (mode==MODE_SIGNAL_GEN) fpga_enter_siggen_mode();
    else if (mode==MODE_OSCILLOSCOPE) fpga_enter_scope_mode();
    else {
        GPIOC->clr=1U<<11;
        settings_selected=0;
#ifdef CH1_STREAM
#ifdef CAN_LISTEN
        if (dest==DEST_CAN) {
            cl_enter();
            if (!cl_active()) {
                menu_modes(DEST_CAN);
                scope_show_popup("CAN unavailable");
            }
        }
#endif
        if (dest==DEST_STREAM) stream_enter();
#endif
    }
}

static void set_rate(fpga_acquire_t mode,uint8_t target)
{
    scope_state_t *ss=scope_state_get();
    if (!fpga_apply_acquire(mode,target)) {
        scope_show_popup("Acquire NOT SET");
        return;
    }
    ss->timebase_idx=target;
    char label[12],msg[26];
    scope_timebase_label(target,label,sizeof label);
    snprintf(msg,sizeof msg,"H=%s/div",label);
    scope_show_popup(msg);
}

static void step_rate(int dir)
{
    fpga_acquire_t mode=fpga_acq_mode_requested();
    uint8_t old=fpga_acq_rate_idx_get(), next=acquire_step(mode,old,dir);
    if (old!=next) set_rate(mode,next);
    else if (mode!=FPGA_ACQ_PLAIN) scope_show_popup("Acquire limit");
}

static void arrow_target(unsigned i)
{
    scope_state_get()->cursor.mode=CURSOR_OFF;
    scope_trig_level_focus=i==1;
    scope_hpos_focus=i==2;
    scope_mask_focus=i==3;
}

void menu_apply(menu_id_t id,unsigned item,unsigned channel)
{
    scope_state_t *ss=scope_state_get();
    channel_state_t *c=channel?&ss->ch2:&ss->ch1;
    if (id!=IM_CH1 && id!=IM_CH2 && id!=IM_ACQUIRE && id!=IM_LEVEL &&
        menu_checked(id,channel)==(int)item) return;
    switch (id) {
    case IM_MODES: case IM_RETURN: enter_destination(item); break;
#ifdef AWG
    case IM_TOOLSET:
        if (aw_busy() || aw_library_busy() || gen_fsk_active() ||
            siggen_get_config()->output_enabled || fw_loader_active() || meter_log_active() ||
            scope_mask_state()==MASK_PF_TEACHING || scope_mask_hold_active()) {
            scope_show_popup("Stop GEN, mask or logging");
            break;
        }
        enter_destination(DEST_SCOPE);
        probe_open(item);
        break;
#endif
    case IM_ARROWS: arrow_target(item); break;
    case IM_CH1: case IM_CH2:
        if (!item) {
            if (!set_channel_enabled(ss,channel)) break;
            if (c->enabled) active_channel=channel;
            else if (active_channel==channel) active_channel=1-channel;
        } else {
            active_channel=channel;
            arrow_target(0);
        }
        break;
    case IM_COUPLING:
        if (fpga_apply_coupling(channel,item)) c->coupling=item;
        else scope_show_popup("Coupling NOT SET");
        break;
    case IM_PROBE: c->probe=item; break;
    case IM_ACQUIRE:
        set_rate(item,acquire_target(item,fpga_acq_rate_idx_get()));
        break;
    case IM_READOUT: scope_strip_preset_set(item); break;
    case IM_CURSOR:
        ss->cursor.mode=item;
        ss->cursor.active=item==CURSOR_HORIZONTAL?CURSOR_SEL_H1:CURSOR_SEL_V1;
        break;
    case IM_MASK:
        if (item==0) {
            if (scope_mask_state()==MASK_PF_EMPTY) teach_mask();
        } else if (item==1 || item==4) {
            if (!mask_req(SCOPE_MASK_REQ_CLEAR,0,0,0)) scope_show_popup("Mask busy");
            else scope_mask_focus=false;
        } else if (!mask_req(SCOPE_MASK_REQ_STOPFAIL,item==2,0,0)) scope_show_popup("Mask busy");
        break;
    case IM_MODE: ss->trigger.mode=item; break;
    case IM_EDGE:
        if (trig_source_to(item/2)) ss->trigger.edge=item%2;
        else scope_show_popup("Source NOT SET");
        break;
    case IM_LEVEL:
        if (item) scope_key_trig_50();
        else arrow_target(1);
        break;
    case IM_VIEW: choose_view(item); break;
    case IM_WINDOW:
#ifdef DISPLAY_PIPELINE
        if (!spectrum_request(SPEC_SET_WINDOW+item)) scope_show_popup("Display busy");
#else
        fft_set_window(item);
#endif
        break;
#ifdef DISPLAY_PIPELINE
    case IM_SPAN:
        if (!spectrum_request(SPEC_SET_SPAN+item)) scope_show_popup("Display busy");
        break;
#endif
    default: break;
    }
}

static void show_modes(QueueHandle_t dq)
{
    settings_depth=settings_sub_selected=0;
    menu_modes(0);
    send_cmd(dq,DCMD_MENU_CHANGED);
}

#ifdef CH1_STREAM
/* Also observe exits requested by the PC. Never start a new destination
 * until the stream queue or CAN reader has released the bus. */
static unsigned exclusive_owner;
static void check_tool_exit(QueueHandle_t dq)
{
#ifdef CAN_LISTEN
    if (cl_active()) { exclusive_owner=DEST_CAN; return; }
#endif
    if (stream_active()) { exclusive_owner=DEST_STREAM; return; }
    if (exclusive_owner) {
        menu_modes(exclusive_owner);
        exclusive_owner=0;
        send_cmd(dq,DCMD_REDRAW_ALL);
    }
}
#endif

static uint8_t input_handle_button(button_id_t button, QueueHandle_t dq, bool recovery)
{
    scope_state_t *ss = scope_state_get();
    uint8_t cmd = DCMD_REDRAW_ALL;
    char pb[24];
#ifdef DISPLAY_PIPELINE
    display_input_tick=xTaskGetTickCount();
    if (display_pattern) {
        display_pattern=false;
        display_repaint=true;
        if (button!=BTN_POWER) return DCMD_REDRAW_ALL;
    }
#endif

#ifdef CH1_STREAM
#ifdef CAN_LISTEN
    if (cl_active() && button!=BTN_POWER) {
        cl_key(button);
        send_cmd(dq,DCMD_DRAW_SETTINGS);
        return DCMD_DRAW_SETTINGS;
    }
#endif
    if (stream_active() && button!=BTN_POWER) {
        if (button==BTN_OK) {
            stream_exit();
        }
        return DCMD_REDRAW_ALL;
    }
#endif
    if (settings_app_active() && button != BTN_POWER) {
        settings_app_key(button);
        cmd = button == BTN_MENU ? DCMD_REDRAW_ALL : DCMD_DRAW_SETTINGS;
        send_cmd(dq, cmd);
        return cmd;
    }
    bool was_open=menu_current().root!=0;
#ifdef AWG
    if (probe_active()) {
        if (button!=BTN_POWER) {
            probe_key(button);
            send_cmd(dq,DCMD_REDRAW_ALL);
            return DCMD_REDRAW_ALL;
        }
        (void)probe_close();
    }
    if (button==BTN_POWER) aw_leave(false);
    if (!was_open && current_mode==MODE_SIGNAL_GEN && aw_key(button)) {
        send_cmd(dq,DCMD_DRAW_SIGGEN);
        return DCMD_DRAW_SIGGEN;
    }
#endif
    if (button==BTN_POWER) menu_cancel();
    else if (menu_key(button)) {
        bool open=menu_current().root!=0;
        if (current_mode==MODE_OSCILLOSCOPE)
            scope_bars_after_key(was_open,open,settings_now_ms());
        if (!open) {
            uint32_t now=settings_now_ms();
            settings_store_note_change(now);
            (void)settings_store_service(now);
        }
        cmd=open?DCMD_MENU_CHANGED:DCMD_REDRAW_ALL;
        send_cmd(dq,cmd);
        return cmd;
    }
    if (current_mode==MODE_SETTINGS && sound_key(button)) {
        send_cmd(dq,DCMD_DRAW_SETTINGS);
        return DCMD_DRAW_SETTINGS;
    }
#ifdef CH1_STREAM
    if (current_mode==MODE_MULTIMETER && guard_active() && button!=BTN_POWER) {
        /* Synthetic taps reach this dispatcher too. OK is consumed only
         * at the physical edge below. MENU always cancels the request. */
        if (button==BTN_MENU || button==BTN_MOVE) guard_cancel(button==BTN_MOVE);
        else if (button==BTN_AUTO) {
            guard_leave();
            meter_submode=gi_restore(meter_submode);
            meter_autoselect_start(700U);
        }
        send_cmd(dq,DCMD_DRAW_METER);
        return DCMD_DRAW_METER;
    }
#endif
    if (current_mode==MODE_MULTIMETER && monitor_key(button)) {
        send_cmd(dq,DCMD_DRAW_METER);
        return DCMD_DRAW_METER;
    }
    /* Meter softkeys and the two pickers own their input. */
    if (current_mode == MODE_MULTIMETER) {
        int8_t sk = softkey_slot_for_button(button);
        bool picking = meter_picker_active() && button != BTN_POWER;
        if (picking || sk >= 0) {
            if (picking) meter_picker_key(button);
            else (void)meter_softkey_press(sk);
            cmd = DCMD_DRAW_METER;
            send_cmd(dq, cmd);
            /* Same settings hook as the end of this function: a softkey
             * changes saved state (function, view) like any other button. */
            uint32_t now = settings_now_ms();
            settings_store_note_change(now);
            (void)settings_store_service(now);
            return cmd;
        }
    }
    /* Unassigned buttons on FFT and X-Y must not reach hidden controls. */
    if (current_mode==MODE_OSCILLOSCOPE && softkey_slot_for_button(button)>=0)
        return DCMD_MENU_CHANGED;

    switch (button) {

    /* -- Mode / Navigation ---------------------------------------- */

    case BTN_MENU:
        if (current_mode==MODE_SETTINGS && settings_depth>0) {
            settings_depth=settings_depth==5 ? 4 : 0;
            settings_sub_selected=0;
            (void)settings_store_flush(settings_now_ms());
            send_cmd(dq,cmd);
        } else show_modes(dq);
        break;

    case BTN_CH1:
    case BTN_CH2: /* scope menu handled above */
        break;

    /* -- Trigger -------------------------------------------------- */

    /* In the scope, TRIGGER and MOVE are softkeys (scope_softkey.c, caught
     * before this switch): TRIGGER opens the trigger menu, MOVE is "Arrows".
     * Other modes get a plain redraw. */
    case BTN_TRIGGER:
    case BTN_MOVE:
        send_cmd(dq, cmd);
        break;

    /* -- Save (screenshot) ---------------------------------------- */

    case BTN_SAVE:
#if defined(FPGA_BENCH_SAVE_PC12) && FPGA_BENCH_SAVE_PC12
        /* BENCH IMAGES ONLY (guest-warmtest*). Until 2026-10-03 this was gated
         * on FPGA_WARM_HANDOFF_TEST, which the release image (guest-coldtrace)
         * also defines -- so in v0.4.0 SAVE silently flipped CH1's input PATH
         * relay (PC12: direct vs ~30x attenuated, set per range by the range
         * table), leaving the volts/div calibration wrong until the next range
         * change. It now needs its own flag.
         *
         * Warm-handoff bench build: SAVE toggles the input-routing relay
         * PC12 for a live A/B. Bench run 4 (2026-08-12) showed the input
         * path connected but AC-coupled — finger noise passes, DC blocked —
         * and PC12 (driven LOW by our approximate range table) is the
         * suspected coupling/routing select. Pure GPIO relay write (Exp C:
         * signal relay, not a config strap); costs nothing to flip live. */
        if (current_mode == MODE_OSCILLOSCOPE) {
            if (GPIOC->odt & (1U << 12)) {
                GPIOC->clr = (1U << 12);
                scope_show_popup("PC12: LOW");
            } else {
                GPIOC->scr = (1U << 12);
                scope_show_popup("PC12: HIGH");
            }
            send_cmd(dq, cmd);
            break;
        }
#endif
#if defined(FPGA_PIN_SWEEP_BUILD) && FPGA_PIN_SWEEP_BUILD
        /* Bench build: SAVE runs the RECONFIG_N candidate pin sweep instead of
         * its normal action. Gated to a button and run from here — NOT from
         * fpga_init — so a bad pulse costs a power-cycle rather than a failed
         * boot; three failed boots latch the bootloader into SAFE MODE, which
         * this unit has already done twice. Re-runnable without a reflash. */
        if (current_mode == MODE_OSCILLOSCOPE) {
            scope_show_popup("PIN SWEEP...");
            fpga_reconfig_pin_sweep();
            send_cmd(dq, cmd);
            break;
        }
#endif
        if (current_mode == MODE_MULTIMETER) {
            meter_toggle_debug_overlay();
            send_cmd(dq, cmd);
        } else {
            /* There is no on-device screenshot store: src/util/screenshot.c has
             * no caller, and writing the stock FAT volume is not implemented.
             * Until 2026-10-03 this printed "SAVED #n" and wrote nothing
             * (audit P3, dev plan 2.6) -- a confirmation of something that
             * never happened. Say so instead. Screenshots work over USB:
             * scripts/screenshot.py (CRC-verified, needs a held screen). */
            scope_show_popup("SAVE: not in this build");
            send_cmd(dq, cmd);
        }
        break;

    /* -- Auto ----------------------------------------------------- */

    case BTN_AUTO:
        if (current_mode == MODE_MULTIMETER) {
            meter_autoselect_status_t st;
            meter_autoselect_get_status(&st);
            if (st.state == METER_AUTOSELECT_RUNNING) {
                meter_autoselect_cancel();
                scope_show_popup("AUTO CANCEL");
            } else if (meter_autoselect_start(700U)) {
                scope_show_popup("AUTO DMM");
            } else {
                scope_show_popup("AUTO ERR");
            }
            cmd = DCMD_DRAW_METER;
            send_cmd(dq, cmd);
        } else if (current_mode == MODE_OSCILLOSCOPE) {
#ifdef FEATURE_FFT
            if (scope_view != SCOPE_VIEW_TIME) {
#ifdef DISPLAY_PIPELINE
                spectrum_request(SPEC_AUTO);
#else
                /* Auto-configure the spectrum view on what it actually
                 * analyses: the live CH1 record (head skipped, as the views
                 * do) when there is one, the demo signal only otherwise —
                 * and never in the live-capture builds, where the demo is
                 * compiled out (scope_ui.c fft_prepare_input). */
                int16_t *sbuf = fft_get_sample_buf();
                const volatile uint8_t *b = fpga_get_ch1_buf();
                if (sbuf && fpga_data_ready() && b != NULL) {
                    uint16_t n = fft_live_prepare((const uint8_t *)b,
                                                  FPGA_ADC_BUF_SIZE,
                                                  sbuf, FFT_SIZE);
                    fft_live_add_frac(sbuf, (const int8_t *)fpga_acq_frac(b), n);
                    if (n > 0)
                        fft_auto_configure(sbuf, n);
                }
#if !(defined(FPGA_WARM_HANDOFF_TEST) && FPGA_WARM_HANDOFF_TEST)
                else if (sbuf) {
                    test_signal_generate(TEST_SIG_SQUARE, sbuf,
                                         FFT_SIZE, fft_get_config()->sample_rate_hz,
                                         1000.0f, 0.0f, 0.8f);
                    fft_auto_configure(sbuf, FFT_SIZE);
                }
#endif
#endif
                send_cmd(dq, cmd);
                break;
            }
#endif
            /* Time view: kept free for Autoset (#68). It was the mask key
             * until 2026-12-21; the mask is Measure -> Mask. */
            popup_and_redraw(dq, "No Autoset yet");
        }
        break;

    /* -- PRM / SELECT --------------------------------------------- */

    /* In the scope, PRM and SELECT are softkeys (View, Measure); see the
     * dispatcher at the top of this function. */
    case BTN_PRM:
        if (current_mode == MODE_SIGNAL_GEN) {
            /* Cycle frequency presets: 1 -> 10 -> 100 -> 1k -> 10k -> 25k -> 1 Hz */
            const siggen_config_t *sc = siggen_get_config();
            float f = sc->frequency_hz;
            if (f < 10.0f) f = 10.0f;
            else if (f < 100.0f) f = 100.0f;
            else if (f < 1000.0f) f = 1000.0f;
            else if (f < 10000.0f) f = 10000.0f;
            else if (f < 25000.0f) f = 25000.0f;
            else f = 1.0f;
            siggen_set_frequency(f);
            /* DCMD_DRAW_SIGGEN, not the default DCMD_REDRAW_ALL: the
             * generator panel owns rows 16..223 and repaints them itself,
             * so a full-screen clear + status/info bar repaint on every
             * adjustment was pure flicker. The display task also gates
             * DCMD_DRAW_SIGGEN on the settings actually moving, which
             * REDRAW_ALL cannot be gated on (it is the hard invalidate —
             * see main.c). Applies to all seven siggen adjustments. */
            cmd = DCMD_DRAW_SIGGEN;
            send_cmd(dq, cmd);
        }
        break;

    case BTN_SELECT:
        if (current_mode == MODE_SIGNAL_GEN) {
            siggen_cycle_waveform();
            cmd = DCMD_DRAW_SIGGEN;
            send_cmd(dq, cmd);
        } else if (current_mode == MODE_SETTINGS &&
                   settings_depth == 5) {
            /* Resistor calc: simulate measurement */
            resistor_calc_simulate_measure();
            cmd = DCMD_DRAW_SETTINGS;
            send_cmd(dq, cmd);
        } else if (current_mode == MODE_SETTINGS &&
                   settings_depth == 4) {
            /* Component tester: cycle component type */
            comp_test_cycle_type();
            cmd = DCMD_DRAW_SETTINGS;
            send_cmd(dq, cmd);
        }
        break;

    /* -- UP / DOWN ------------------------------------------------ */

    case BTN_UP:
        if (current_mode == MODE_SETTINGS) {
            if (settings_depth == 5) {
                resistor_calc_change_color(1);
            } else if (settings_depth == 0) {
                if (settings_selected > 0) settings_selected--;
            } else if (settings_depth == 3) {
                if (settings_sub_selected > 0) settings_sub_selected--;
            } else if (settings_depth == 1) {
                if (settings_sub_selected > 0) settings_sub_selected--;
            }
            cmd = DCMD_DRAW_SETTINGS;
            send_cmd(dq, cmd);
        }
        /* Cursor movement in scope time view */
        else if (current_mode == MODE_OSCILLOSCOPE &&
                 ss->cursor.mode != CURSOR_OFF) {
            scope_cursor_move(-4);
            cmd = DCMD_DRAW_SCOPE;
            send_cmd(dq, cmd);
        }
#ifdef FEATURE_FFT
        else if (current_mode == MODE_OSCILLOSCOPE &&
                 scope_view != SCOPE_VIEW_TIME) {
#ifdef DISPLAY_PIPELINE
            spectrum_request(SPEC_UP);
#else
            fft_adjust_ref_level(5.0f);
#endif
            send_cmd(dq, cmd);
        }
#endif
        else if (current_mode == MODE_OSCILLOSCOPE && mask_focus_active()) {
            mask_adjust_tol(+2, 0, pb, sizeof(pb));
            popup_and_redraw(dq, pb);
        }
        else if (current_mode == MODE_OSCILLOSCOPE && scope_trig_level_focus) {
            trig_level_key(+1, pb, sizeof(pb));
            popup_and_redraw(dq, pb);
        }
        else if (current_mode == MODE_OSCILLOSCOPE) {
            channel_state_t *ch = (active_channel == 0) ? &ss->ch1 : &ss->ch2;
            scope_adjust_vdiv(ch, 1);
            /* Push it to the RELAYS. Before 2026-08-20 (EXP-19) this line did
             * not exist and the button only changed the label and the
             * counts->volts k while the frontend stayed at the boot range —
             * the decorative-timebase-button bug (EXP-17), on the axis where
             * it prints a confidently wrong VOLTAGE. */
            const bool vd_ok = fpga_apply_vdiv((uint8_t)(active_channel + 1),
                                               ch->vdiv_idx);
            /* Same derived label the status bar shows — see scope_cal.h.
             * Two different volts/div strings for one range would be worse
             * than the wrong one we replaced. */
            char vd[12];
            scope_cal_range_label((uint8_t)(active_channel + 1),
                                  ch->vdiv_idx, vd, sizeof(vd));
            snprintf(pb, sizeof(pb), vd_ok ? "CH%d %s/div" : "CH%d %s NOT SET",
                     active_channel + 1, vd);
            popup_and_redraw(dq, pb);
        }
        else if (current_mode == MODE_MULTIMETER &&
                 meter_layout == METER_LAYOUT_FUSE) {
            fuse_next_rating();   /* UP = larger */
            send_cmd(dq, cmd);
        }
        else if (current_mode == MODE_MULTIMETER &&
                 meter_layout == METER_LAYOUT_LIMITS) {
            meter_limits_nudge(+1);
            cmd = DCMD_DRAW_METER;
            send_cmd(dq, cmd);
        }
        else if (current_mode == MODE_SIGNAL_GEN) {
            siggen_amplitude_up();
            cmd = DCMD_DRAW_SIGGEN;
            send_cmd(dq, cmd);
        }
        break;

    case BTN_DOWN:
        if (current_mode == MODE_SETTINGS) {
            if (settings_depth == 5) {
                resistor_calc_change_color(-1);
            } else if (settings_depth == 0) {
                if (settings_selected < SETTINGS_ITEM_COUNT - 1)
                    settings_selected++;
            } else if (settings_depth == 3) {
                /* Math/persist sub-menu: 3 items (0,1,2) */
                if (settings_sub_selected < 2) settings_sub_selected++;
            } else if (settings_depth == 1) {
                if (settings_sub_selected < SETTINGS_OSC_ITEM_COUNT - 1)
                    settings_sub_selected++;
            }
            cmd = DCMD_DRAW_SETTINGS;
            send_cmd(dq, cmd);
        }
        /* Cursor movement */
        else if (current_mode == MODE_OSCILLOSCOPE &&
                 ss->cursor.mode != CURSOR_OFF) {
            scope_cursor_move(4);
            cmd = DCMD_DRAW_SCOPE;
            send_cmd(dq, cmd);
        }
#ifdef FEATURE_FFT
        else if (current_mode == MODE_OSCILLOSCOPE &&
                 scope_view != SCOPE_VIEW_TIME) {
#ifdef DISPLAY_PIPELINE
            spectrum_request(SPEC_DOWN);
#else
            fft_adjust_ref_level(-5.0f);
#endif
            send_cmd(dq, cmd);
        }
#endif
        else if (current_mode == MODE_OSCILLOSCOPE && mask_focus_active()) {
            mask_adjust_tol(-2, 0, pb, sizeof(pb));
            popup_and_redraw(dq, pb);
        }
        else if (current_mode == MODE_OSCILLOSCOPE && scope_trig_level_focus) {
            trig_level_key(-1, pb, sizeof(pb));
            popup_and_redraw(dq, pb);
        }
        else if (current_mode == MODE_OSCILLOSCOPE) {
            channel_state_t *ch = (active_channel == 0) ? &ss->ch1 : &ss->ch2;
            scope_adjust_vdiv(ch, -1);
            /* Push it to the RELAYS. Before 2026-08-20 (EXP-19) this line did
             * not exist and the button only changed the label and the
             * counts->volts k while the frontend stayed at the boot range —
             * the decorative-timebase-button bug (EXP-17), on the axis where
             * it prints a confidently wrong VOLTAGE. */
            const bool vd_ok = fpga_apply_vdiv((uint8_t)(active_channel + 1),
                                               ch->vdiv_idx);
            /* Same derived label the status bar shows — see scope_cal.h.
             * Two different volts/div strings for one range would be worse
             * than the wrong one we replaced. */
            char vd[12];
            scope_cal_range_label((uint8_t)(active_channel + 1),
                                  ch->vdiv_idx, vd, sizeof(vd));
            snprintf(pb, sizeof(pb), vd_ok ? "CH%d %s/div" : "CH%d %s NOT SET",
                     active_channel + 1, vd);
            popup_and_redraw(dq, pb);
        }
        else if (current_mode == MODE_MULTIMETER &&
                 meter_layout == METER_LAYOUT_FUSE) {
            fuse_prev_rating();
            send_cmd(dq, cmd);
        }
        else if (current_mode == MODE_MULTIMETER &&
                 meter_layout == METER_LAYOUT_LIMITS) {
            meter_limits_nudge(-1);
            cmd = DCMD_DRAW_METER;
            send_cmd(dq, cmd);
        }
        else if (current_mode == MODE_SIGNAL_GEN) {
            siggen_amplitude_down();
            cmd = DCMD_DRAW_SIGGEN;
            send_cmd(dq, cmd);
        }
        break;

    /* -- LEFT / RIGHT --------------------------------------------- */

    case BTN_LEFT:
        if (current_mode == MODE_SETTINGS && settings_depth == 0 &&
            (settings_selected == 2 || settings_selected == 3 ||
             settings_selected == 7)) {
            if (settings_selected == 2)
                auto_off_step(-1);
            else if (settings_selected == 3)
                theme_cycle_reverse();
            else
                startup_mode_adjust(-1);
            cmd = DCMD_DRAW_SETTINGS;
            send_cmd(dq, cmd);
        }
        else if (current_mode == MODE_SETTINGS && settings_depth == 1) {
            osc_settings_adjust(-1);
            cmd = DCMD_DRAW_SETTINGS;
            send_cmd(dq, cmd);
        }
        else if (current_mode == MODE_SETTINGS && settings_depth == 5) {
            resistor_calc_move_band(-1);
            cmd = DCMD_DRAW_SETTINGS;
            send_cmd(dq, cmd);
        }
        /* Cursor: switch active cursor */
        else if (current_mode == MODE_OSCILLOSCOPE &&
            ss->cursor.mode != CURSOR_OFF) {
            scope_cursor_next_sel();
            cmd = DCMD_DRAW_SCOPE;
            send_cmd(dq, cmd);
        }
        /* Meter: fuse type or previous sub-mode */
        else if (current_mode == MODE_MULTIMETER) {
            if (meter_layout == METER_LAYOUT_FUSE) {
                fuse_prev_type();
            } else {
                meter_function_step(-1);
            }
            send_cmd(dq, cmd);
        }
#ifdef FEATURE_FFT
        else if (current_mode == MODE_OSCILLOSCOPE &&
            scope_view != SCOPE_VIEW_TIME) {
#ifdef DISPLAY_PIPELINE
            spectrum_request(SPEC_IN);
#else
            fft_zoom_in();
#endif
            send_cmd(dq, cmd);
        }
#endif
        else if (current_mode == MODE_SIGNAL_GEN) {
            siggen_duty_cycle_down();
            cmd = DCMD_DRAW_SIGGEN;
            send_cmd(dq, cmd);
        }
        else if (current_mode == MODE_OSCILLOSCOPE && mask_focus_active()) {
            mask_adjust_tol(0, -1, pb, sizeof(pb));
            popup_and_redraw(dq, pb);
        }
        else if (current_mode == MODE_OSCILLOSCOPE && scope_hpos_focus) {
            trig_position_move(-1, pb, sizeof(pb));
            popup_and_redraw(dq, pb);
        }
        else if (current_mode == MODE_OSCILLOSCOPE) {
            step_rate(-1);
            send_cmd(dq,DCMD_DRAW_SCOPE);
        }
        break;

    case BTN_RIGHT:
        if (current_mode == MODE_SETTINGS && settings_depth == 0 &&
            (settings_selected == 2 || settings_selected == 3 ||
             settings_selected == 7)) {
            if (settings_selected == 2)
                auto_off_step(1);
            else if (settings_selected == 3)
                theme_cycle();
            else
                startup_mode_adjust(1);
            cmd = DCMD_DRAW_SETTINGS;
            send_cmd(dq, cmd);
        }
        else if (current_mode == MODE_SETTINGS && settings_depth == 1) {
            osc_settings_adjust(+1);
            cmd = DCMD_DRAW_SETTINGS;
            send_cmd(dq, cmd);
        }
        else if (current_mode == MODE_SETTINGS && settings_depth == 5) {
            resistor_calc_move_band(1);
            cmd = DCMD_DRAW_SETTINGS;
            send_cmd(dq, cmd);
        }
        /* Cursor: switch active cursor */
        else if (current_mode == MODE_OSCILLOSCOPE &&
            ss->cursor.mode != CURSOR_OFF) {
            scope_cursor_next_sel();
            cmd = DCMD_DRAW_SCOPE;
            send_cmd(dq, cmd);
        }
        /* Meter: fuse type or next sub-mode */
        else if (current_mode == MODE_MULTIMETER) {
            if (meter_layout == METER_LAYOUT_FUSE) {
                fuse_next_type();
            } else {
                meter_function_step(+1);
            }
            send_cmd(dq, cmd);
        }
#ifdef FEATURE_FFT
        else if (current_mode == MODE_OSCILLOSCOPE &&
            scope_view != SCOPE_VIEW_TIME) {
#ifdef DISPLAY_PIPELINE
            spectrum_request(SPEC_OUT);
#else
            fft_zoom_out();
#endif
            send_cmd(dq, cmd);
        }
#endif
        else if (current_mode == MODE_SIGNAL_GEN) {
            siggen_duty_cycle_up();
            cmd = DCMD_DRAW_SIGGEN;
            send_cmd(dq, cmd);
        }
        else if (current_mode == MODE_OSCILLOSCOPE && mask_focus_active()) {
            mask_adjust_tol(0, +1, pb, sizeof(pb));
            popup_and_redraw(dq, pb);
        }
        else if (current_mode == MODE_OSCILLOSCOPE && scope_hpos_focus) {
            trig_position_move(+1, pb, sizeof(pb));
            popup_and_redraw(dq, pb);
        }
        else if (current_mode == MODE_OSCILLOSCOPE) {
            step_rate(1);
            send_cmd(dq,DCMD_DRAW_SCOPE);
        }
        break;

    /* -- OK ------------------------------------------------------- */

    case BTN_OK:
        if (current_mode == MODE_SETTINGS) {
#ifdef DISPLAY_PIPELINE
            if (!settings_depth && settings_selected==SET_RENDER)
                cmd=DCMD_DRAW_SETTINGS;
#endif
            input_handle_settings_ok();
            send_cmd(dq, cmd);
        } else if (current_mode == MODE_SIGNAL_GEN) {
            const siggen_config_t *sc = siggen_get_config();
            siggen_enable(!sc->output_enabled);
            cmd = DCMD_DRAW_SIGGEN;
            send_cmd(dq, cmd);
        } else if (current_mode == MODE_MULTIMETER) {
            /* OK = Hold (softkey UI): freeze the reading on screen now. */
            meter_hold_toggle_now();
            cmd = DCMD_DRAW_METER;
            send_cmd(dq, cmd);
        } else if (current_mode == MODE_OSCILLOSCOPE) {
            if (scope_mask_hold_active()) {
                /* A mask failure is being held (stop-on-fail): OK resumes
                 * testing rather than toggling RUN/STOP, which would leave
                 * the acquisition frozen behind a STOP the user never set. */
                (void)scope_mask_post(SCOPE_MASK_REQ_RELEASE, 0, 0, 0);
                scope_show_popup("MASK: RESUME");
            } else if (ss->running && ss->trigger.mode == TRIG_SINGLE &&
                       fpga_acq_trigger_state() == FPGA_TRIG_ST_DONE) {
                /* SINGLE has its record: OK takes another, as on most
                 * scopes (F32: until 2026-12-16 only re-selecting the mode
                 * re-armed it). A second OK while armed is STOP, below. */
                fpga_acq_single_rearm();
                scope_show_popup("SINGLE: armed");
            } else {
                scope_toggle_running(ss);
                /* RUN into SINGLE is a fresh shot, not the old record. */
                if (ss->running && ss->trigger.mode == TRIG_SINGLE)
                    fpga_acq_single_rearm();
                scope_show_popup(ss->running ? "RUN" : "STOP");
            }
            send_cmd(dq, cmd);
        }
        break;

    /* -- Power ---------------------------------------------------- */

    case BTN_POWER:
        {
            const theme_t *th = theme_get();
            uint16_t bg = th->status_bar_bg;

            /* MENU + POWER → clean handoff to the factory IAP bootloader.
             * The FNIRSI bootloader at 0x08000000 checks the MENU key at
             * reset; the user is holding it, so a plain reset (NOT the DFU
             * magic-word path — that was for our retired HID bootloader)
             * lands in stock upgrade mode. Replaces the old behavior where
             * POWER alone hit the shutdown countdown and MENU+POWER froze.
             * The bootloader draws its own "firmware upgrade" screen, so no
             * delay/message here — reset immediately while MENU is still down. */
            if (recovery && button_scan_power_pair()) {
                /* Reboot boundary — same reasoning as the DFU entry above. */
                (void)settings_store_flush(settings_now_ms());
                if (!button_scan_power_pair()) break;
                audio_shutdown(false);
                __DSB();
                NVIC_SystemReset();
                while (1) { }
            }

            /* Claim the screen. The display task keeps repainting live modes
             * every 50 ms tick, so an overlay drawn inline from this task was
             * overdrawn within one frame in scope mode ("flashing countdown",
             * 2026-08-20). ui_modal_active makes the display task drop all
             * rendering; the short delay lets a frame already in flight
             * finish before we paint over it. */
            claim_overlay();
            vTaskDelay(pdMS_TO_TICKS(120));

            /* Countdown 3..2..1 while POWER button held. The full overlay is
             * repainted each second (cheap: one rect + two strings) so even a
             * frame that slipped past the modal claim heals within 1 s. */
            for (int countdown = 3; countdown > 0; countdown--) {
                char digit[2] = { '0' + countdown, '\0' };
                lcd_fill_rect(60, 80, 200, 80, bg);
                font_draw_string_center(160, 88, "Hold to power off",
                                        th->warning, bg, &font_medium);
                font_draw_string_center(160, 115, digit,
                                        th->text_primary, bg, &font_large);

                /* Wait 1 second, polling button every 50ms */
                for (int i = 0; i < 20; i++) {
                    vTaskDelay(pdMS_TO_TICKS(50));
                    /* PC8 active LOW — if released, cancel */
                    if (GPIOC->idt & (1U << 8)) {
                        /* Button released — cancel, hand the screen back */
                        ui_modal_active = false;
                        send_cmd(dq, DCMD_REDRAW_ALL);
                        goto power_done;
                    }
                }
            }

            /* Still held after 3 seconds — power off */
            input_power_off();
        }
        power_done:
        break;

    default:
        break;
    }

    /* Any scope key keeps the softkey bar up; CH1/CH2 open a menu, which
     * brings it up (scope_layout.h). */
    if (current_mode == MODE_OSCILLOSCOPE && button != BTN_MENU)
        scope_bars_after_key(false, false, settings_now_ms());

    /* Settings persistence, once per button, after the handler has had its
     * effect. note_change() is a struct compare — no flash access at all when
     * nothing changed, which is the overwhelming majority of presses.
     * service() writes only once a change has been quiet for the settle
     * window, so holding an arrow key through ten values costs one record. */
    {
        uint32_t now = settings_now_ms();
        settings_store_note_change(now);
        (void)settings_store_service(now);
    }

    return cmd;
}

/* Physical gestures are resolved here before the ordinary single-tap
 * dispatch. The display task alone paints the non-modal guide. */
static key_state_t keys;
static volatile uint32_t guide;

static key_policy_t key_policy(void)
{
    key_policy_t p = { .vertical = NAV, .horizontal = NAV };
    uint32_t context = current_mode;
    bool exclusive = false;
#ifdef CH1_STREAM
    exclusive = stream_active();
#ifdef CAN_LISTEN
    exclusive |= cl_active();
#endif
#endif
#ifdef AWG
    if (probe_active()) {
        p.context=KEY_MENU_BACK | (1u<<16);
        p.layer=APP_KEYS;
        p.horizontal=p.vertical=ONCE;
        return p;
    }
#endif
    menu_state_t m=menu_current();
    if (m.root) {
        p.context=0x80000000u | ((uint32_t)m.root<<8) | m.child;
        if (m.root!=IM_MODES && m.root!=IM_RETURN) p.context|=KEY_MENU_BACK;
        return p;
    }
    if (exclusive || settings_app_active() || meter_picker_active() || monitor_editing() ||
        (current_mode==MODE_SETTINGS && settings_depth)) context|=KEY_MENU_BACK;
    if (exclusive) context |= 1u << 12;
    else if (settings_app_active()) {
        p.layer = APP_KEYS;
        p.horizontal = p.vertical = ONCE;
    } else if (current_mode == MODE_MULTIMETER) {
        if (!meter_picker_active() && !monitor_editing()) {
            p.layer = METER_KEYS;
            p.horizontal = ONCE;
        }
    } else if (current_mode == MODE_SETTINGS) {
        /* Changing the selected row must not retarget a held horizontal
         * adjustment to another option or relay. */
        p.horizontal = ONCE;
    } else if (current_mode == MODE_OSCILLOSCOPE) {
        const scope_state_t *ss = scope_state_get();
        bool time = true;
#ifdef FEATURE_FFT
        time = scope_view == SCOPE_VIEW_TIME;
        context |= (uint32_t)scope_view << 8;
#endif
#ifdef FEATURE_FFT
        if (scope_view == SCOPE_VIEW_SPLIT) p.layer = SCOPE_KEYS;
#endif
        if (time) {
            p.layer = SCOPE_KEYS;
            if (ss->cursor.mode == CURSOR_OFF && !mask_focus_active()) {
                p.horizontal = scope_hpos_focus ? TRIG : TIMEBASE;
                p.vertical = scope_trig_level_focus ? TRIG : RANGE;
            }
        }
        context |= (uint32_t)active_channel << 13;
    }
    if (current_mode == MODE_SETTINGS) context |= (uint32_t)settings_depth << 4;
    p.context = context | ((uint32_t)p.layer << 20) |
                ((uint32_t)p.horizontal << 24) | ((uint32_t)p.vertical << 28);
    return p;
}

static void shortcut(button_id_t key, const key_actions_t *a, QueueHandle_t dq)
{
    int dir = (key == BTN_RIGHT || key == BTN_UP) ? 1 : -1;
    bool horiz = key == BTN_LEFT || key == BTN_RIGHT;
    if (current_mode != MODE_OSCILLOSCOPE) return;
    if (a->modifier == BTN_PRM) {
        scope_pan(horiz ? dir * ((a->repeated & KEY(key)) ? 4 : 1) : 0,
                  horiz ? 0 : -dir, key == BTN_SELECT);
        /* Display task picks up the latest offsets on its next frame. */
    } else {
        const scope_state_t *ss = scope_state_get();
        char pb[32] = {0};
        if (key == BTN_SELECT) scope_key_trig_50();
        else if (key == BTN_CH1 || key == BTN_CH2) {
            bool second = key == BTN_CH2;
            if (!(second ? ss->ch2.enabled : ss->ch1.enabled))
                scope_show_popup("Channel off");
            else if (!trig_source_to(second)) scope_show_popup("Source unchanged");
        } else if (horiz) trig_position_move(dir, pb, sizeof pb);
        else trig_level_key(dir, pb, sizeof pb);
        if (pb[0]) scope_show_popup(pb);
        send_cmd(dq, DCMD_DRAW_SCOPE);
    }
    settings_store_note_change(settings_now_ms());
}

static void update_guide(QueueHandle_t dq)
{
    uint32_t next = keys.guide ? (1u << 16) | keys.modified : 0;
    if (next != guide) {
        guide = next;
        if (!next) {
#ifdef DISPLAY_PIPELINE
            display_repaint = true;
#else
            send_cmd(dq, DCMD_REDRAW_ALL);
#endif
        }
        (void)dq;
    }
}

uint32_t input_key_wait(uint32_t now) { return keys_wait(&keys, now); }

void input_key_resync(uint16_t held, QueueHandle_t dq)
{
    keys_cancel(&keys, held);
    update_guide(dq);
}

static void accepted_key(button_id_t b,QueueHandle_t dq,bool recovery,bool repeat)
{
    unsigned before=meter_submode;
    bool held=meter_hold_is_on();
    bool preview=current_mode==MODE_SETTINGS &&
        (settings_depth==SOUND_PREVIEW ||
         (settings_depth==SOUND_MENU && settings_sub_selected<3 && b==BTN_OK));
    uint8_t cmd=input_handle_button(b,dq,recovery);
    if (preview || repeat || b==BTN_POWER || !cmd) return;
    if (current_mode==MODE_MULTIMETER && before!=meter_submode) audio_cue(FX_FUNCTION);
    else if (current_mode==MODE_MULTIMETER && held!=meter_hold_is_on())
        audio_cue(held?FX_LIVE:FX_HOLD);
    else audio_cue(b==BTN_MENU ? FX_BACK : b==BTN_OK ? FX_ACCEPT : FX_CLICK);
}

#ifdef METER_LOG
void input_meter_remote(QueueHandle_t dq, bool local)
{
    bool blocked=local || keys.held || meter_picker_active() || monitor_editing() ||
                 settings_app_active() || stream_active();
#ifdef CAN_LISTEN
    blocked=blocked || cl_active();
#endif
    menu_id_t root=menu_current().root;
#ifdef AWG
    blocked=blocked || probe_active();
#endif
    int dest=instrument_take(blocked || (root && root!=IM_MODES && root!=IM_RETURN));
    if (dest>=0) {
        menu_cancel();
        enter_destination((unsigned)dest);
        input_key_resync(keys.held,dq);
        send_cmd(dq,DCMD_REDRAW_ALL);
        return;
    }
    if (meter_log_input(blocked || root)) {
        audio_cue(FX_FUNCTION);
        send_cmd(dq,DCMD_DRAW_METER);
    }
}
#endif

void input_keys(const key_event_t *e, uint32_t now, QueueHandle_t dq)
{
#ifdef CH1_STREAM
#if defined(RESIDENT) && !defined(SDR_GUEST)
    if (gen_fsk_active() && e && (e->tap || e->held)) {
        gen_fsk_cancel();
        input_key_resync(e->held, dq);
        return;
    }
#endif
    check_tool_exit(dq);
#endif
#ifdef PAIRED_APPS
    if (swap_phase) {
        if (swap_phase==2) return;
        if (menu_current().root!=IM_SWAP || now-swap_tick>30000u ||
            (e && (e->held & KEY(BTN_MENU)))) {
            swap_phase=0;
            menu_open(IM_MODES);
            input_key_resync(e?e->held:0,dq);
        } else if (e && !e->tap && (int32_t)(e->ms-swap_tick)>=0) {
            if (swap_phase==1 && swap_released && e->held==KEY(BTN_OK) &&
                e->ms-swap_tick>=250u &&
                !e->blocked && !fw_loader_active()) swap_phase=2;
            swap_released=!e->held && !e->blocked;
        }
        return;
    }
#endif
    key_policy_t policy = key_policy();
    if (e && e->tap) {
#ifdef CH1_STREAM
        if(current_mode==MODE_SETTINGS && settings_depth==INTERLOCK_MENU) return;
#endif
        if (!input_auto_off_activity(dq))
            accepted_key((button_id_t)e->tap, dq, false,false);
        if (key_policy().context != policy.context) input_key_resync(keys.held, dq);
        return;
    }
#ifdef CH1_STREAM
    uint16_t before_keys=keys.held;
#endif
    key_actions_t a = keys_step(&keys, policy, e ? e->held : keys.held,
                                e ? e->blocked : 0, e ? e->ms : now, !e);
    if ((a.press || a.chord || (e && e->held)) && input_auto_off_activity(dq)) {
        input_key_resync(keys.held, dq);
        return;
    }
#ifdef CH1_STREAM
    if (current_mode==MODE_SETTINGS && settings_depth==INTERLOCK_MENU &&
        (!e || e->tap || e->blocked || a.recovery || a.repeated || a.chord))
        a.press &= ~KEY(BTN_OK);
    if (guard_active() && current_mode==MODE_MULTIMETER && !menu_current().root) {
        guard_t g=guard_view();
        /* Require all keys up, then one new debounced physical OK after
         * the prompt was armed. Exclude injected taps and queued edges. */
        if (e && !e->tap && gi_ok_edge(e->ms*portTICK_PERIOD_MS,g.since,before_keys,
            e->held,a.press,KEY(BTN_OK),e->blocked || a.repeated || a.recovery || a.chord)) {
            guard_ok(g.epoch);
            return;
        }
        if (a.long_menu) guard_cancel(false);
        a.chord=0;
    }
#endif
    update_guide(dq);
    if (a.long_menu) {
#ifdef AWG
        if (probe_active() && !probe_close()) return;
        if (aw_live.edge) aw_stop();
#endif
        monitor_cancel();
        audio_preview(-1);
#ifdef CH1_STREAM
#ifdef CAN_LISTEN
        if (cl_active()) cl_key(CL_KEY_EXIT);
        else
#endif
        if (stream_active()) stream_exit();
        else
#endif
        {
            if (settings_app_active()) settings_app_key(BTN_MENU);
            show_modes(dq);
        }
        input_key_resync(keys.held,dq);
        return;
    }
    for (unsigned i = 1; i <= BTN_POWER; ++i) {
        if (a.chord & KEY(i)) shortcut((button_id_t)i, &a, dq);
        else if (a.press & KEY(i)) accepted_key((button_id_t)i, dq, a.recovery,a.repeated & KEY(i));
        else continue;
        if (key_policy().context != policy.context) {
            input_key_resync(keys.held, dq);
            break;
        }
    }
}

void input_guide_draw(void)
{
    uint32_t g = guide;
    if (!g || ui_modal_active || current_mode != MODE_OSCILLOSCOPE) return;
    const theme_t *t = theme_get();
    const uint16_t bg = t->status_bar_bg;
    /* Cover the readout and softkeys. Opaque text boxes repaint each
     * line directly, so the guide needs no full-screen clear. */
    const uint16_t height = font_small.height;
    const uint16_t rows = 4;
    uint16_t y = LCD_HEIGHT - rows * height - 4;
    lcd_fill_rect(0, y, LCD_WIDTH, 2, t->ch1);
    y += 2;
    font_draw_string_box(0, y, 160, "PRM   L/R  Pan both",
        g & (KEY(BTN_LEFT)|KEY(BTN_RIGHT)) ? t->highlight : t->text_primary, bg, &font_small, FONT_ALIGN_CENTER);
    font_draw_string_box(160, y, 160, "U/D  Move channel",
        g & (KEY(BTN_UP)|KEY(BTN_DOWN)) ? t->highlight : t->text_primary, bg, &font_small, FONT_ALIGN_CENTER);
    y += height;
    font_draw_string_box(0, y, 320, "SELECT  Reset positions",
        g & KEY(BTN_SELECT) ? t->highlight : t->text_primary, bg, &font_small, FONT_ALIGN_CENTER);
    y += height;
    font_draw_string_box(0, y, 320, "TRIGGER   L/R  Position     U/D  Level",
        t->highlight, bg, &font_small, FONT_ALIGN_CENTER);
    y += height;
    font_draw_string_box(0, y, 320, "CH1/CH2  Source     SELECT  Midpoint",
        t->highlight, bg, &font_small, FONT_ALIGN_CENTER);
    lcd_fill_rect(0, LCD_HEIGHT-2, LCD_WIDTH, 2, bg);
}
