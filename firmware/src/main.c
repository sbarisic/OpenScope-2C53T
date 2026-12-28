/*
 * OpenScope 2C53T - Custom Firmware
 *
 * Target: Artery AT32F403A (ARM Cortex-M4F @ 240MHz)
 * Display: ST7789V 320x240 via EXMC/XMC
 * RTOS: FreeRTOS
 *
 * This firmware initializes the LCD, draws a scope-like UI,
 * and responds to button inputs for mode selection.
 */

#include "at32f403a_407.h"
#include "cal_dump.h"

/* AT32 clock config (from at32f403a_gcc/user/) */
extern void system_clock_config(void);
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "timers.h"

/* Include our drivers and UI */
#include "lcd.h"
#include "ui.h"
#include "presenter.h"
#include "profile_record.h"
#include "audio_ui.h"
#include "audio_record.h"
#include "scope_softkey.h"
#include "scope_geom.h"
#include "scope_layout.h"
#include "signal_gen.h"
#include "watchdog.h"
#include "scope_state.h"
#include "scope_cal.h"
#include "meter_log.h"
#include "input_handler.h"
#include "power_dialog.h"
#include "instrument_menu.h"
#ifdef AWG
#include "probe_tool.h"
#endif
#include "settings_apps.h"
#include "theme.h"
#include "math_channel.h"
#include "component_test.h"
#include "persistence.h"
#include "button_scan.h"
#include "continuity_buzzer.h"
#include "dfu_boot.h"
#include "battery.h"
#include "battery_profile.h"
#ifdef BATTERY_PROFILES
#include "awg_output.h"
#include "fw_loader.h"
#endif
#ifdef RS3
#include "rs3_boot.h"
#endif
#include "fpga.h"
#include "meter_autoselect.h"
#include "meter_interlock.h"
#include "meter_data.h"
#include "meter_voltage_wave.h"
#include "flash_fs.h"
#include "settings_store.h"
#include "cal_backup.h"
#include "usb_debug.h"
#include "stream.h"
#ifdef CAN_LISTEN
#include "can_listen.h"
#endif
#include "rtt.h"
#include "fault.h"
#include "power.h"
#include "charge_screen.h"
#include "redraw_gate.h"
#include "drawstat.h"
#include "scope_mask.h"

/* ═══════════════════════════════════════════════════════════════════
 * Global State (extern'd via ui.h for UI modules)
 * ═══════════════════════════════════════════════════════════════════ */

#if FPGA_WARM_HANDOFF_TEST
/* Warm-handoff build: boot straight into scope mode — the LCD (scope screen +
 * debug overlay) is the only readout on the bench unit (USB CDC dead). */
volatile device_mode_t current_mode = MODE_OSCILLOSCOPE;
#else
volatile device_mode_t current_mode = MODE_MULTIMETER;
#endif
#if defined(CH1_STREAM) && !FPGA_METER_SUBMODES
#error "guest-stream needs meter function selection and scope frontend restoration"
#endif

/* Preserve scope startup for streaming and for guest-coldtrace (EXP-23).
 * A saved choice still takes precedence. */
#if defined(CH1_STREAM) || (FPGA_WARM_HANDOFF_TEST && !FPGA_METER_SUBMODES)
#define STARTUP_MODE_DEFAULT  STARTUP_SCOPE
#else
#define STARTUP_MODE_DEFAULT  STARTUP_METER
#endif
volatile startup_mode_t startup_mode = STARTUP_MODE_DEFAULT;
volatile uint32_t      uptime_seconds = 0;
volatile int8_t        settings_selected = 0;
volatile int8_t        settings_depth = 0;
volatile int8_t        settings_sub_selected = 0;
volatile uint8_t       active_channel = 0;  /* 0=CH1, 1=CH2 */
volatile uint8_t       meter_submode = 0;   /* 0-10: current meter sub-mode */
volatile uint8_t       meter_layout = 0;   /* 0=full, 1=chart, 2=stats, 3=fuse */
volatile bool          meter_rel_enabled = false;  /* Relative/delta mode */
volatile float         meter_rel_reference = 0.0f;
volatile bool          meter_hold_enabled = false;  /* Auto-hold mode */
volatile bool          meter_hold_locked = false;   /* Hold has captured */
volatile float         meter_hold_value = 0.0f;

/* Fuse tester state */
volatile uint8_t       fuse_type = 0;               /* FUSE_TYPE_ATO_ATC */
volatile uint8_t       fuse_rating_idx = 6;          /* 10 A (index 6 in the ATO table) */
volatile uint8_t       fuse_view = 0;                /* FUSE_VIEW_DETAIL */
volatile float         fuse_scan_threshold_mv = 0.1f; /* Scan: DRAW at or above this drop */

/* Modal overlay lock. While true, the display task suppresses ALL rendering
 * (queue commands are drained and dropped, periodic repaints skipped) so an
 * overlay painted from another task such as the auto-off countdown
 * stays on screen instead of being overdrawn
 * by the next scope frame. The overlay owner clears the flag and sends
 * DCMD_REDRAW_ALL to hand the screen back. */
volatile bool          ui_modal_active = false;

/* Scope feature toggles */
volatile bool          math_enabled = false;
volatile uint8_t       math_op = 0;        /* MATH_ADD */
volatile bool          persist_enabled = false;

#if !defined(EMULATOR_BUILD) && !defined(STARTUP_SETTINGS_RAM_ONLY)
#define STARTUP_SETTINGS_ADDR     0x080FF800u
#define STARTUP_SETTINGS_MAGIC    0x3243534Fu  /* "OSC2", little-endian */
#define STARTUP_SETTINGS_VERSION  1u

/* OpenScope v1 record, fixed little-endian words in the final 2 KiB page
 * (docs/design/resource_planning.md). The AT32F403A HAL places this page
 * in bank 2. Neither the calibration page nor the W25Q is involved. */
#define STARTUP_PAGE_WORDS  (2048u / sizeof(uint32_t))
static const volatile uint32_t *const startup_page =
    (const volatile uint32_t *)STARTUP_SETTINGS_ADDR;

static uint32_t startup_settings_checksum(uint32_t mode)
{
    return STARTUP_SETTINGS_MAGIC ^ STARTUP_SETTINGS_VERSION ^ mode ^ 0x5A5AA5A5u;
}

static bool startup_record_valid(void)
{
    return startup_page[0] == STARTUP_SETTINGS_MAGIC &&
           startup_page[1] == STARTUP_SETTINGS_VERSION &&
           startup_page[2] < STARTUP_COUNT &&
           startup_page[3] == startup_settings_checksum(startup_page[2]);
}

static audio_config_t saved_audio;
static bool audio_written;
static bool program_full(unsigned i,uint16_t mv)
{
    uint32_t addr=STARTUP_SETTINGS_ADDR+4*i;
    uint32_t check=battery_commit(mv);
    return flash_word_program(addr,BATTERY_V1)==FLASH_OPERATE_DONE &&
           startup_page[i]==BATTERY_V1 &&
           flash_word_program(addr+4,check)==FLASH_OPERATE_DONE &&
           startup_page[i+1]==check;
}
#ifdef CH1_STREAM
static bool saved_enabled;
static guard_limits_t saved_limits={GI_DEFAULT,GI_DEFAULT};
#define PREF_WORDS (AUDIO_WORDS+3)
static bool limits_changed(void) {return saved_enabled!=guard_enabled || memcmp(&guard_limits,&saved_limits,sizeof saved_limits)!=0;}
#else
#define PREF_WORDS AUDIO_WORDS
static bool limits_changed(void) {return false;}
#endif
static bool program_audio(unsigned i)
{
    audio_record_t r={AUDIO_V1,audio_config,0};
    r.check=audio_checksum(&r);
    for (unsigned j=0;j<AUDIO_WORDS;j++) {
        uint32_t w;
        memcpy(&w,(const char *)&r+4*j,4);
        if (w!=UINT32_MAX && flash_word_program(STARTUP_SETTINGS_ADDR+4*(i+j),w)!=FLASH_OPERATE_DONE)
            return false;
        if (startup_page[i+j]!=w) return false;
    }
#ifdef CH1_STREAM
    /* Repack both preferences on compaction, writing the guard checksum
     * last. A torn record must inhibit further erases. */
    uint32_t packed=guard_limits.dc|((uint32_t)guard_limits.ac<<16);
    if (guard_enabled) packed|=0x80000000u;
    uint32_t tail[3]={GUARD_V2,packed,guard_v2_check(packed)};
    for (unsigned j=0;j<3;j++) {
        unsigned index=i+AUDIO_WORDS+j;
        if (flash_word_program(STARTUP_SETTINGS_ADDR+4*index,tail[j])!=FLASH_OPERATE_DONE ||
            startup_page[index]!=tail[j]) return false;
    }
    saved_limits=guard_limits;
    saved_enabled=guard_enabled;
#endif
    saved_audio=r.data;
    audio_written=true;
    return true;
}
static bool program_menu(unsigned i,unsigned id,uint32_t v);
static bool startup_mode_save(startup_mode_t mode)
{
#ifdef DISPLAY_PIPELINE
    bool quality=display_quality;
#else
    bool quality=false;
#endif
    const uint32_t words[] = { STARTUP_SETTINGS_MAGIC, STARTUP_SETTINGS_VERSION,
                               (uint32_t)mode, startup_settings_checksum(mode),
                               QUALITY_V1, ~QUALITY_V1 };
    /* Never erase unrecognized data. Skip erasure entirely on first use.
     * A partial v1 write may be retried if it stopped between words. */
    uint32_t menus[PREF_COUNT];
    memset(menus,255,sizeof menus);
    unsigned used = 0;
    while (used < 4 && startup_page[used] != UINT32_MAX) ++used;
#ifdef DISPLAY_PIPELINE
    if (used==4 && (!profile_writable(startup_page,6) ||
                    !pref_decode_page(menus,NULL,startup_page,STARTUP_PAGE_WORDS,NULL,NULL,NULL))) return false;
    for (unsigned i = used==4 ? STARTUP_PAGE_WORDS : used; i < STARTUP_PAGE_WORDS; ++i)
#else
    for (unsigned i = used; i < STARTUP_PAGE_WORDS; ++i)
#endif
        if (startup_page[i] != UINT32_MAX) return false;
    if ((used >= 1 && startup_page[0] != STARTUP_SETTINGS_MAGIC) ||
        (used >= 2 && startup_page[1] != STARTUP_SETTINGS_VERSION) ||
        (used >= 3 && startup_page[2] >= STARTUP_COUNT) ||
        (used == 4 && !startup_record_valid())) return false;

#ifdef CH1_STREAM
    /* A power cut during single-page compaction cannot distinguish an
     * erased page from a new device. Never compact an armed guard away.
     * Reserve the last append for a local transition back to Off. */
    if (used && saved_enabled) return false;
#ifdef RS3
    /* Without a proven second page, never erase the only good record. */
    if (used) return false;
#endif
#endif
    /* Program the checksum last so startup_mode_load ignores a torn record.
     * Lock bank 2 on every exit and verify through volatile reads. */
    flash_bank2_unlock();
    bool ok = used == 0 || flash_sector_erase(STARTUP_SETTINGS_ADDR) == FLASH_OPERATE_DONE;
    for (unsigned i = 0; ok && i < (quality ? 6u : 4u); ++i)
        ok = flash_word_program(STARTUP_SETTINGS_ADDR + 4u * i, words[i]) == FLASH_OPERATE_DONE;
    unsigned next=6;
    if (ok && (audio_written || limits_changed() || memcmp(&audio_config,&saved_audio,sizeof saved_audio))) {
        ok=program_audio(next);
        next+=PREF_WORDS;
    }
    for (unsigned id=0;ok && id<PREF_COUNT;id++) if (menus[id]!=UINT32_MAX) {
        ok=program_menu(next,id,menus[id]);
        next+=3;
    }
    if (ok && battery_full_mv) ok=program_full(next,battery_full_mv);
    flash_bank2_lock();
    return ok && startup_record_valid() && startup_page[2] == (uint32_t)mode &&
           (quality ? profile_quality(startup_page) :
            (startup_page[4]==UINT32_MAX && startup_page[5]==UINT32_MAX));
}
#endif

#if defined(STARTUP_SETTINGS_ADDR)
#include "menu_store.inc"
#endif

static void startup_mode_load(void)
{
#ifdef STARTUP_SETTINGS_ADDR
    saved_audio=audio_config;
#ifdef CH1_STREAM
    if (!startup_record_valid()) {
        for (unsigned j=0;j<STARTUP_PAGE_WORDS;++j)
            if (startup_page[j]!=UINT32_MAX) guard_config_fault=guard_enabled=true;
    }
#endif
    if (startup_record_valid()) {
#ifdef CH1_STREAM
        if (!pref_decode_all(&guard_enabled,startup_page,STARTUP_PAGE_WORDS,&audio_config,&guard_limits,&battery_full_mv))
            guard_config_fault=guard_enabled=true;
        saved_enabled=guard_enabled;
        saved_limits=guard_limits;
#else
        (void)pref_decode_all(NULL,startup_page,STARTUP_PAGE_WORDS,&audio_config,NULL,&battery_full_mv);
#endif
        saved_audio=audio_config;
        /* BAT1 may precede the first audio record. */
        audio_written=startup_page[6]!=UINT32_MAX;
        startup_mode = (startup_mode_t)startup_page[2];
#ifdef DISPLAY_PIPELINE
        display_quality=profile_quality(startup_page);
#ifdef RS3
        uint32_t choice=menu_pref_read(PREF_BOOT);
        if(menu_valid(PREF_BOOT,choice)) {
            startup_mode=(startup_mode_t)(choice&1u);
            display_quality=!!(choice&2u);
        }
#endif
#endif
    }
#endif
}

#if defined(RS3) && !defined(RS3_MANAGER)
bool rs_save_global(unsigned level,unsigned alerts)
{
    if(guard_config_fault || limits_changed() || level>10 || alerts>10) return false;
    uint32_t v=menu_pref_read(PREF_SCOPE);
    if(v==UINT32_MAX) v=0;
    v=(v&~3u)|theme_get_id();
    /* Reject a full page before committing only the theme. */
    if(level!=saved_audio.ui || alerts!=saved_audio.alerts) {
        unsigned used=scan_menu_page(NULL,NULL);
        unsigned need=PREF_WORDS*(guard_enabled?2:1)+(v!=menu_pref_read(PREF_SCOPE)?3:0);
        if(used && used+need>STARTUP_PAGE_WORDS) return false;
    }
    if(!menu_pref_save(PREF_SCOPE,v)) return false;
    if(level==saved_audio.ui && alerts==saved_audio.alerts) return true;
    vTaskSuspendAll();
    unsigned i=scan_menu_page(NULL,NULL);
    bool ok=i && i+PREF_WORDS*(guard_enabled?2:1)<=STARTUP_PAGE_WORDS;
    if(ok) {
        audio_config.ui=level;
        audio_config.alerts=alerts;
        flash_bank2_unlock();
        ok=program_audio(i);
        flash_bank2_lock();
        if(!ok) audio_config=saved_audio;
    }
    (void)xTaskResumeAll();
    return ok;
}
#endif

bool battery_save_full(uint16_t mv)
{
#ifdef STARTUP_SETTINGS_ADDR
    if (mv && !battery_full_valid(mv)) return false;
    vTaskSuspendAll();
    uint16_t prior=battery_full_mv;
    bool ok=prior==mv;
    if (!ok) {
        unsigned i=audio_scan(startup_page,STARTUP_PAGE_WORDS,NULL);
        /* Leave space for the interlock's mandatory Off append. */
        unsigned reserve=0;
#ifdef CH1_STREAM
        if (saved_enabled || guard_enabled) reserve=PREF_WORDS;
#endif
        if (i && startup_record_valid() && profile_writable(startup_page,6) &&
            i+2+reserve<=STARTUP_PAGE_WORDS) {
            flash_bank2_unlock();
            ok=program_full(i,mv);
            flash_bank2_lock();
        } else if (!reserve) {
            /* The existing compactor rejects unknown or torn records. */
            battery_full_mv=mv;
            ok=startup_mode_save(startup_mode);
        }
        battery_full_mv=ok ? mv : prior;
    }
    (void)xTaskResumeAll();
    return ok;
#else
    (void)mv;
    return false;
#endif
}

void save_audio(bool flush)
{
#ifdef STARTUP_SETTINGS_ADDR
    static uint32_t failed;
    uint32_t now=xTaskGetTickCount();
    if (!audio_dirty || (!flush && (now-audio_edited<1800 || (failed && now-failed<30000))))
        return;
    vTaskSuspendAll();
    bool ok=audio_valid(&audio_config);
    if (ok && (limits_changed() || memcmp(&saved_audio,&audio_config,sizeof saved_audio))) {
        unsigned i=audio_scan(startup_page,STARTUP_PAGE_WORDS,NULL);
#ifdef CH1_STREAM
        if(guard_enabled && i+2*PREF_WORDS>STARTUP_PAGE_WORDS) i=0;
#endif
        if (i && startup_record_valid() && profile_writable(startup_page,6) &&
            i+PREF_WORDS<=STARTUP_PAGE_WORDS) {
            flash_bank2_unlock();
            ok=program_audio(i);
            flash_bank2_lock();
        } else ok=startup_mode_save(startup_mode);
    }
    audio_dirty=false;
    (void)xTaskResumeAll();
    if (!ok) {
        failed=now;
#ifdef CH1_STREAM
        if(saved_enabled && !guard_enabled) guard_policy(true);
#endif
        scope_show_popup("Preferences save failed");
    }
#else
    (void)flush;
#endif
}

const char *startup_mode_name(startup_mode_t mode)
{
    switch (mode) {
    case STARTUP_SCOPE: return "Scope";
    case STARTUP_METER: return "Meter";
    default:            return "?";
    }
}

#ifdef STARTUP_SETTINGS_ADDR
static bool save_boot_choice(startup_mode_t mode)
{
#if defined(RS3) && defined(DISPLAY_PIPELINE)
    _Static_assert(STARTUP_COUNT==2,"extend PREF_BOOT before adding startup modes");
    /* Legacy clients stored these fields in the non-appendable prefix.
     * Keep it intact and honor the interlock reserve on every append. */
    if(startup_record_valid())
        return menu_pref_save(PREF_BOOT,(unsigned)mode | (display_quality?2u:0u));
#endif
    return startup_mode_save(mode);
}
#endif

void startup_mode_set(startup_mode_t mode)
{
    if ((unsigned)mode >= STARTUP_COUNT || startup_mode == mode) return;
#ifndef STARTUP_SETTINGS_ADDR
    startup_mode = mode;
#else
    /* Both the Settings menu and the USB shell can request a change. */
    vTaskSuspendAll();
    if (startup_mode != mode && save_boot_choice(mode))
        startup_mode = mode;
    (void)xTaskResumeAll();
#endif
}

#ifdef DISPLAY_PIPELINE
void display_change_profile(void)
{
    if (current_mode!=MODE_SETTINGS || stream_active()) return;
    vTaskSuspendAll();
    uint8_t prior=display_quality;
    display_quality=!prior;
#ifdef STARTUP_SETTINGS_ADDR
    if (!save_boot_choice(startup_mode)) {
        display_quality=prior;
        scope_show_popup("Save failed");
    }
#endif
    (void)xTaskResumeAll();
}
#endif

void startup_mode_adjust(int dir)
{
    int next = (int)startup_mode + dir;
    while (next < 0) next += STARTUP_COUNT;
    startup_mode_set((startup_mode_t)(next % STARTUP_COUNT));
}

static device_mode_t startup_target_mode(void)
{
    switch (startup_mode) {
    case STARTUP_METER:
        return MODE_MULTIMETER;
    case STARTUP_SCOPE:
    default:
        return MODE_OSCILLOSCOPE;
    }
}

#ifdef FEATURE_FFT
volatile scope_view_t scope_view = SCOPE_VIEW_TIME;
fft_result_t fft_result;
#endif

/* FreeRTOS handles */
static TaskHandle_t  xDisplayTaskHandle = NULL;
static TaskHandle_t  xInputTaskHandle   = NULL;
static QueueHandle_t xDisplayQueue      = NULL;
static QueueHandle_t xInputQueue        = NULL;

/* Health monitor slots (assigned in main, used in task loops) */
static int health_slot_display = -1;
static int health_slot_input   = -1;

/* ═══════════════════════════════════════════════════════════════════
 * Simple delay (used before RTOS starts)
 * ═══════════════════════════════════════════════════════════════════ */

/* delay_ms is declared extern in lcd.h — provide the implementation here */
void delay_ms(uint32_t ms)
{
    volatile uint32_t count;
    while (ms--) {
        count = system_core_clock / 10000;  /* Clock-speed independent */
        while (count--) {
            __asm volatile("nop");
        }
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Redraw gating for the scope and signal-generator screens
 *
 * The multimeter was fixed on 2026-04-04 by refusing to repaint unless
 * its reading counter had moved. Scope and siggen kept the old
 * behaviour: the scope repainted on an unconditional 1 s tick whether or
 * not anything had changed, and took the clear-and-repaint path at the
 * capture rate whenever cursors were on or the view was FFT/waterfall;
 * siggen full-cleared the whole 320x240 on every button press, including
 * presses that hit a clamp and changed nothing.
 *
 * The gate itself is in ui/redraw_gate.h (pure C, host-tested). This
 * file supplies the two "epochs" — hashes over exactly the state each
 * screen renders. Equal epoch + no new samples => the next draw would
 * produce identical pixels.
 *
 * Cadences below are in display-task ticks (50 ms each).
 * ═══════════════════════════════════════════════════════════════════ */

/* Floor between data-driven FULL repaints. The live compositor
 * (draw_scope_live_frame) is exempt — it never blanks — so this only
 * throttles the paths that do clear: FFT, split, waterfall, cursors-on,
 * and the pre-data demo state. 4 ticks = 5 Hz. */
#define SCOPE_FULL_MIN_FRAMES   4

/* Cadence while the screen is genuinely a function of `frame`: the
 * synthetic demo waveform before the first real sample, and the
 * persistence overlay (which decays once per draw). Unchanged from the
 * pre-B2 tick so the demo animation looks the same. */
#define SCOPE_ANIM_TICK_FRAMES  20

/* Idle heartbeat, split by whether the heartbeat blanks the screen.
 *
 * Something must still tick over when nothing changes, because the
 * SCOPE_DEBUG_OVERLAY strip (compiled into every build today, Makefile
 * C_DEFS) shows SPI3 timeout and status counters that move without
 * touching anything the epoch can see — and that strip is the only
 * instrument on bench unit #1.
 *
 * draw_scope_live_frame() redraws that strip as opaque fixed-width text
 * with no refill (scope_ui.c), so when the compositor is available the
 * heartbeat costs no blank and can stay at the pre-B2 1 s. When it is
 * not available the heartbeat is a full clear-and-repaint, and that is
 * the one that was flashing a settled screen once a second forever. */
#define SCOPE_IDLE_LIVE_FRAMES  20    /* 1 s, flicker-free */
#define SCOPE_IDLE_FULL_FRAMES  100   /* 5 s, blanks — back it off */

/* Draw accounting. Non-static on purpose: these are the evidence that
 * the gate works, and they need to be reachable from a debugger or a
 * future overlay without recompiling. */
volatile uint32_t ui_scope_full_draws  = 0;
volatile uint32_t ui_scope_live_draws  = 0;
volatile uint32_t ui_scope_skipped     = 0;
volatile uint32_t ui_siggen_full_draws = 0;
volatile uint32_t ui_siggen_skipped    = 0;

static redraw_gate_t scope_gate  = { 0, 0, 0, false, false };
static redraw_gate_t siggen_gate = { 0, 0, 0, false, false };

/* Hash of everything draw_scope_screen()/draw_fft_screen()/
 * draw_waterfall_screen() read out of program state. Sample data is NOT
 * hashed — that is what the new_data term is for — so this stays valid
 * as the FFT/waterfall/measurement-badge inputs get rewired to real
 * capture. */
/* The bottom info bar is drawn on a full-screen redraw only (DCMD_REDRAW_ALL,
 * which every button path sends). A state change from anywhere else -- the
 * USB shell's `fpga scope trigmode`, `mode scope` -- left it stale: on
 * 2026-09-30 it read "Normal" while the scope was in SINGLE. This hashes
 * exactly what draw_info_bar() prints, and the display loop repaints the
 * bar whenever it changes, whoever changed it. */
static uint32_t g_info_bar_epoch;
/* Set whenever this loop iteration repainted the current non-scope screen,
 * so the out-of-scope popup is re-drawn on top of it (softkey UI P0). */
static bool g_screen_painted;

static uint32_t info_bar_epoch(void)
{
    uint32_t h = REDRAW_EPOCH_SEED;
    h = redraw_epoch_mix(h, (uint32_t)current_mode | ((uint32_t)theme_get_id() << 8));
    if (current_mode == MODE_OSCILLOSCOPE) {
        const scope_state_t *s = scope_state_get();
        h = redraw_epoch_mix(h, (uint32_t)scope_view);
        h = redraw_epoch_mix(h, (uint32_t)s->trigger.mode | ((uint32_t)s->timebase_idx << 8));
        h = redraw_epoch_mix(h, (uint32_t)s->ch1.enabled | ((uint32_t)s->ch1.vdiv_idx << 1)
                                | ((uint32_t)s->ch1.coupling << 8));
        h = redraw_epoch_mix(h, (uint32_t)s->ch2.enabled | ((uint32_t)s->ch2.vdiv_idx << 1)
                                | ((uint32_t)s->ch2.coupling << 8));
        /* Softkey UI P2: the top-bar readout also shows the edge, the
         * selected channel and STOP, and the bottom bar is the softkey bar,
         * whose epoch covers its labels, values and highlights. */
        h = redraw_epoch_mix(h, (uint32_t)s->trigger.edge | ((uint32_t)active_channel << 4)
                                | ((uint32_t)s->running << 8));
        h = redraw_epoch_mix(h, scope_softkeys_epoch());
#ifdef DISPLAY_PIPELINE
        h = redraw_epoch_mix(h, display_timebase());
#endif
        /* The top bar's trigger state (F05) moves without a key press. */
        h = redraw_epoch_mix(h, (uint32_t)fpga_acq_trigger_state()
                                | ((uint32_t)s->trigger.source << 4));
#ifdef FEATURE_FFT
        const fft_config_t *cfg = fft_get_config();
        if (cfg)
            h = redraw_epoch_mix(h, (uint32_t)cfg->window | ((uint32_t)cfg->avg_count << 8)
                                    | ((uint32_t)cfg->max_hold << 24));
#endif
    } else if (current_mode == MODE_MULTIMETER) {
        h = redraw_epoch_mix(h, (uint32_t)meter_submode);
        h = redraw_epoch_mix(h, meter_softkeys_epoch());
    }
    return h;
}

static uint32_t scope_ui_epoch(const scope_state_t *s)
{
    uint32_t h = REDRAW_EPOCH_SEED;

    h = redraw_epoch_mix(h, (uint32_t)theme_get_id());
    h = redraw_epoch_mix(h, (uint32_t)active_channel);
    h = redraw_epoch_mix(h, (uint32_t)s->timebase_idx
                            | ((uint32_t)s->running << 8));
#ifndef EMULATOR_BUILD
    h = redraw_epoch_mix(h, (uint32_t)fpga_wrong_design());
#endif

    h = redraw_epoch_mix(h, (uint32_t)s->ch1.enabled
                            | ((uint32_t)s->ch1.vdiv_idx << 1)
                            | ((uint32_t)s->ch1.coupling << 8)
                            | ((uint32_t)s->ch1.probe    << 12)
                            | ((uint32_t)s->ch1.bw_limit << 16));
    h = redraw_epoch_mix(h, (uint32_t)(uint16_t)s->ch1.position);
    h = redraw_epoch_mix(h, (uint32_t)s->ch2.enabled
                            | ((uint32_t)s->ch2.vdiv_idx << 1)
                            | ((uint32_t)s->ch2.coupling << 8)
                            | ((uint32_t)s->ch2.probe    << 12)
                            | ((uint32_t)s->ch2.bw_limit << 16));
    h = redraw_epoch_mix(h, (uint32_t)(uint16_t)s->ch2.position);

    h = redraw_epoch_mix(h, (uint32_t)s->trigger.mode
                            | ((uint32_t)s->trigger.edge   << 4)
                            | ((uint32_t)s->trigger.source << 8));
    h = redraw_epoch_mix(h, ((uint32_t)(uint16_t)s->trigger.level << 8) | s->trigger.fine);

    h = redraw_epoch_mix(h, (uint32_t)s->cursor.mode
                            | ((uint32_t)s->cursor.active << 4));
    h = redraw_epoch_mix(h, ((uint32_t)s->cursor.v1_x << 16) | s->cursor.v2_x);
    h = redraw_epoch_mix(h, ((uint32_t)s->cursor.h1_y << 16) | s->cursor.h2_y);

    h = redraw_epoch_mix(h, (uint32_t)math_enabled
                            | ((uint32_t)math_op         << 1)
                            | ((uint32_t)persist_enabled << 8));

#ifdef FEATURE_FFT
    h = redraw_epoch_mix(h, (uint32_t)scope_view);
    {
        const fft_config_t *fc = fft_get_config();
        if (fc != NULL) {
            h = redraw_epoch_mix_f(h, fc->ref_level_db);
            h = redraw_epoch_mix_f(h, fc->db_range);
            h = redraw_epoch_mix_f(h, fc->sample_rate_hz);
            h = redraw_epoch_mix(h, (uint32_t)fc->window
                                    | ((uint32_t)fc->peak_count << 8)
                                    | ((uint32_t)fc->avg_count  << 16)
                                    | ((uint32_t)fc->max_hold   << 24));
            h = redraw_epoch_mix(h, ((uint32_t)fc->zoom_start_bin << 16)
                                    | fc->zoom_end_bin);
        }
    }
#endif
    return h;
}

/* Hash of everything draw_siggen_screen() renders. */
#ifdef AWG
#include "awg_ui.h"
#endif
static uint32_t siggen_ui_epoch(void)
{
    uint32_t h = REDRAW_EPOCH_SEED;
    const siggen_config_t *c = siggen_get_config();

    h = redraw_epoch_mix(h, (uint32_t)theme_get_id());
    if (c == NULL) return h;

    h = redraw_epoch_mix(h, (uint32_t)c->waveform
                            | ((uint32_t)c->duty_cycle_pct << 8)
                            | ((uint32_t)c->output_enabled << 16));
    h = redraw_epoch_mix_f(h, c->frequency_hz);
    h = redraw_epoch_mix_f(h, c->amplitude_vpp);
    h = redraw_epoch_mix_f(h, c->offset_v);
#ifdef AWG
    h=redraw_epoch_mix(h,aw_epoch());
#endif
    return h;
}

/* Can this frame be served by the flicker-free column compositor?
 * It draws the trace band only, so anything living outside that band or
 * layered on top (popup, cursors) forces the full path. */
static bool scope_incremental_available(const scope_state_t *s)
{
#ifdef EMULATOR_BUILD
    (void)s;
    return false;   /* draw_scope_live_frame reads FPGA buffers */
#else
#ifdef FEATURE_FFT
    if (scope_view != SCOPE_VIEW_TIME) return false;
#endif
    /* A popup no longer disqualifies the compositor. It used to, and that is
     * what made every timebase change blank the whole screen ten times over:
     * the popup pinned the renderer to the full clear-then-redraw for its
     * entire life. draw_scope_live_frame() now steps around the popup box.
     * Cursors still force the full path — only it draws them. */
    return scope_acquisition_ready()
           && s->cursor.mode == CURSOR_OFF;
#endif
}

/* Softkey bar hidden or shown, plot short or tall (scope_layout.h). Called
 * once a display loop, before anything is drawn. True if it changed. */
static bool scope_layout_service(void)
{
    if (current_mode != MODE_OSCILLOSCOPE) return false;
    if (!menu_current().root && scope_bars_expired((uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS)))
        scope_softkeys_timeout();
    const int h_was = SCOPE_PLOT_H;
    scope_layout_kind_t kind = SCOPE_LAYOUT_OVERLAY;
#ifdef FEATURE_FFT
    if (scope_view == SCOPE_VIEW_WATERFALL)  kind = SCOPE_LAYOUT_FIXED;
    else if (scope_view != SCOPE_VIEW_TIME)  kind = SCOPE_LAYOUT_RESIZE;
#endif
    if (!scope_layout_latch(kind)) return false;
    if (SCOPE_PLOT_H != h_was) {
        scope_cursor_clamp();
        persist_clear();                /* its rows are plot rows */
    }
    return true;
}

/* Single scope render entry point, shared by the queue commands and the
 * periodic path so both always pick the same renderer for a given view. */
static void scope_render_inner(uint32_t frame, redraw_action_t action);

/* Every scope paint, timed by kind (drawstat.h, `ui drawstat`). */
static void scope_render(uint32_t frame, redraw_action_t action)
{
    drawstat_kind_t k = DS_TIME_FULL;
#ifdef FEATURE_FFT
    if      (scope_view == SCOPE_VIEW_FFT)       k = DS_FFT;
    else if (scope_view == SCOPE_VIEW_SPLIT)     k = DS_SPLIT;
    else if (scope_view == SCOPE_VIEW_WATERFALL) k = DS_WATERFALL;
    else if (scope_view == SCOPE_VIEW_XY)        k = DS_XY;
    else
#endif
    if (action == REDRAW_INCREMENTAL)            k = DS_TIME_LIVE;
    drawstat_mark_t m;
    drawstat_begin(&m);
    scope_render_inner(frame, action);
#ifdef DISPLAY_PIPELINE
    lcd_dma_drain();
#endif
#ifndef EMULATOR_BUILD
    if (fpga_wrong_design()) draw_fpga_design_notice();
#endif
    drawstat_end(k, &m);
}

#ifdef FEATURE_FFT
/* Auxiliary views update the readout immediately after a view or bar
 * change. Reformatting it cost 12-23 ms per pass on the 2C53T. */
#ifdef DISPLAY_PIPELINE
#include "measure_stats.h"
volatile measure_stats_t measure_stats;
static bool force_readout;
static bool readout_due;
#endif
static void aux_readout(void)
{
#ifdef DISPLAY_PIPELINE
    if (!force_readout && !readout_due) return;
    force_readout=false;
    readout_due=false;
#endif
    drawstat_mark_t mark;
    drawstat_begin(&mark);
    scope_ui_strip_refresh();
    drawstat_end(DS_STRIP,&mark);
}
#endif

static void scope_render_inner(uint32_t frame, redraw_action_t action)
{
    (void)action;

#ifdef FEATURE_FFT
    /* X-Y borrows the offset references; this restores them when it is
     * left (scope_ui.c, 2026-11-27). */
    scope_xy_note_view(scope_view == SCOPE_VIEW_XY);
    /* The measurement strip below the plot belongs to every view: it
     * measures the record, whatever the plot shows of it. */
    if (scope_view == SCOPE_VIEW_FFT)       { ui_scope_full_draws++;
                                              draw_fft_screen();        aux_readout(); return; }
    if (scope_view == SCOPE_VIEW_SPLIT)     { ui_scope_full_draws++;
                                              draw_split_screen(frame); aux_readout(); return; }
    if (scope_view == SCOPE_VIEW_WATERFALL) { ui_scope_full_draws++;
                                              draw_waterfall_screen();  aux_readout(); return; }
    if (scope_view == SCOPE_VIEW_XY)        { ui_scope_full_draws++;
                                              draw_xy_screen();         aux_readout(); return; }
#endif
#ifndef EMULATOR_BUILD
    if (action == REDRAW_INCREMENTAL) {
        ui_scope_live_draws++;
        draw_scope_live_frame();
        scope_popup_overlay_tick();
        return;
    }
#endif
    ui_scope_full_draws++;
    draw_scope_screen(frame);
}

/* ═══════════════════════════════════════════════════════════════════
 * FreeRTOS Tasks
 * ═══════════════════════════════════════════════════════════════════ */

/*
 * Display Task (Priority 1 — lowest, matches original firmware)
 *
 * Receives display commands via queue and renders the appropriate screen.
 * This is the only task that writes to the LCD.
 */
#ifdef STREAM_BITMAP
/* Chosen once, before the scheduler starts. A streaming boot shares the
 * one-second battery/status job with the low-priority display loop. */
static bool display_owns_status;
static void update_status(unsigned periods);

#ifdef BATTERY_PROFILES
volatile uint8_t bp_choice, bp_active, bp_duty=100;
volatile uint32_t bp_sleeps;
static volatile uint32_t bp_key_ms, bp_wave_ms;
static volatile bool bp_seen_wave;

void bp_wave_request(void)
{
    bp_wave_ms=xTaskGetTickCount();
    bp_seen_wave=true;
}

void bp_touch(void) { bp_key_ms=xTaskGetTickCount(); }

bool bp_busy(void)
{
    return aw_busy() || siggen_get_config()->output_enabled || gen_fsk_active() ||
           meter_log_active() || guard_active() || meter_autoselect_is_running() ||
           stream_active() || fw_loader_active() || fpga_holdlog_active() ||
#ifdef CAN_LISTEN
           cl_active() ||
#endif
           bp_recent(xTaskGetTickCount(),bp_wave_ms,bp_seen_wave);
}

void vApplicationIdleHook(void)
{
    /* Cortex-M4 ordinary sleep only. Preserve the PLL, USB, ADC sampling,
     * 1 ms scheduler tick and watchdog. An interrupt ends WFI and a missed
     * wakeup is bounded by the next tick. Count entries, not energy. */
    if (bp_active) {
        ++bp_sleeps;
        __DSB();
        __WFI();
        __ISB();
    }
}

static bool battery_display(void)
{
    if (!bp_choice && !bp_active) return false;
    bool leave=!menu_is_battery(menu_current().child) || ui_modal_active || bp_busy();
    if (leave) bp_choice=BP_NORMAL;
    unsigned profile=bp_target(bp_choice,leave);
    if (bp_active && !profile) {
        display_repaint=true;
        display_history_reset();
    }
    bp_active=profile;
    unsigned duty=bp_light(profile,xTaskGetTickCount(),bp_key_ms);
    if (duty!=bp_duty) {
        lcd_set_brightness(duty);
        bp_duty=duty;
    }
    return profile!=BP_NORMAL;
}
#endif
#endif

#if defined(DISPLAY_PIPELINE) && !defined(SDR_GUEST)
/* Hold at a frame boundary without suspending a task inside an LCD write.
 * Release between calls so a timed-out USB transfer cannot wedge the UI. */
static volatile bool snapshot_requested,snapshot_ready;
bool display_snapshot_begin(void)
{
    TickType_t start=xTaskGetTickCount();
    snapshot_requested=true;
    while (!snapshot_ready) {
        if (xTaskGetTickCount()-start>=pdMS_TO_TICKS(500)) {
            snapshot_requested=false;
            return false;
        }
        vTaskDelay(1);
    }
    return true;
}
void display_snapshot_end(void) { snapshot_requested=false; }
#endif

static void vDisplayTask(void *pvParameters)
{
    (void)pvParameters;
    uint8_t cmd;
    uint32_t frame = 0;

    /* The splash is already on screen — main() paints it before the backlight
     * comes up and before the FPGA config sequence, so by the time this task
     * runs it has typically been visible for seconds. Hold it briefly for
     * builds where init is fast (emulator, warm boots), then move on. */
    vTaskDelay(pdMS_TO_TICKS(750));

    /* Initial draw */
    (void)scope_layout_service();
    lcd_clear(theme_get()->background);
    draw_status_bar();
    draw_info_bar();
    if (current_mode == MODE_MULTIMETER) {
        draw_meter_screen();
    } else {
        draw_scope_screen(0);
    }

    for (;;) {
        health_sample_stacks();
#ifdef STREAM_BITMAP
        if (display_owns_status) {
            static TickType_t last_status;
            TickType_t elapsed=xTaskGetTickCount()-last_status;
            if (elapsed>=pdMS_TO_TICKS(1000)) {
                /* No catch-up bursts of battery readings after a slow draw. */
                TickType_t periods=elapsed/pdMS_TO_TICKS(1000);
                last_status+=periods*pdMS_TO_TICKS(1000);
                update_status(periods);
            }
        }
#endif
#ifdef DISPLAY_PIPELINE
        display_tick_end();
#ifndef SDR_GUEST
        taskENTER_CRITICAL();
        while (snapshot_requested) {
            snapshot_ready=true;
            taskEXIT_CRITICAL();
            health_checkin(health_slot_display);
            vTaskDelay(1);
            taskENTER_CRITICAL();
        }
        snapshot_ready=false;
        taskEXIT_CRITICAL();
#endif
#endif
        /* POWER is drawn by the display owner so it can be cancelled
         * without losing the underlying menu, edits or acquisition state. */
        static unsigned shown_power;
        unsigned power_view=input_power_view();
        if (power_view && !ui_modal_active) {
#ifdef DISPLAY_PIPELINE
            (void)display_due();
            if (ui_modal_active) continue;
#endif
            if (!shown_power) {
                menu_uncover();
#ifdef BATTERY_PROFILES
                if (!bp_duty) {
                    lcd_set_brightness(10);
                    bp_duty=10;
                }
#endif
            }
            if (power_view!=shown_power) power_dialog_draw(power_view,shown_power);
            shown_power=power_view;
            health_checkin(health_slot_display);
            if (battery_shutdown_due()) draw_status_bar();
#ifdef DISPLAY_PIPELINE
            if (current_mode==MODE_MULTIMETER) (void)meter_observe();
            display_tick_end();
#endif
            (void)xQueueReceive(xDisplayQueue,&cmd,pdMS_TO_TICKS(40));
            continue;
        }
        if (shown_power) {
            shown_power=0;
#ifdef BATTERY_PROFILES
            bp_touch();
#endif
#ifdef AWG
            if (probe_active()) probe_invalidate();
#endif
#ifdef DISPLAY_PIPELINE
            display_repaint=true;
#else
            uint8_t redraw=DCMD_REDRAW_ALL;
            xQueueSend(xDisplayQueue,&redraw,0);
#endif
        }
#ifdef DISPLAY_PIPELINE
        /* Preserve the legacy 50 ms animation time base even if the
         * display task wakes for a command or a calibration sample. */
#ifdef BATTERY_PROFILES
        if (battery_display()) {
            /* Leave screenshot synchronization and the battery timer above
             * this point. No hidden FFT, acquisition display or animations.
             * Meter safety and audio consumers still see the live DMM. */
            bool got=xQueueReceive(xDisplayQueue,&cmd,pdMS_TO_TICKS(40))==pdTRUE;
            health_checkin(health_slot_display);
            if (!battery_display()) continue;
            if (current_mode==MODE_MULTIMETER) (void)meter_observe();
            if (got && cmd==DCMD_DRAW_STATUS_BAR && bp_duty) draw_status_bar();
            if (bp_duty) (void)menu_draw();
            continue;
        }
#endif
        uint32_t wait=display_wait();
#ifdef FEATURE_FFT
        if (wait>1 && spectrum_spare(display_clock.next)) wait=1;
#endif
        bool got_cmd=xQueueReceive(xDisplayQueue,&cmd,wait)==pdTRUE;
        bool due=display_due();
        health_checkin(health_slot_display);
        if (ui_modal_active) continue;
        if (!got_cmd && !due) {
#ifdef FEATURE_FFT
            if (spectrum_spare(display_clock.next)) spectrum_extra(display_clock.next);
#endif
            continue;
        }
#ifdef FEATURE_FFT
        spectrum_service();
        display_history_pause();
#endif
        frame=xTaskGetTickCount()/50u;
        static uint8_t prior_view=255;
        uint8_t view=current_mode==MODE_OSCILLOSCOPE ? scope_view : 255;
        if (prior_view!=view) {
            display_history_reset();
            scope_timing_reset();
            prior_view=view;
        }
        if (view==255 && current_mode!=MODE_SETTINGS) settings_display_invalidate();
        if (display_pattern && view==SCOPE_VIEW_TIME) {
            if (due) display_pattern_draw();
            continue;
        }
        /* A palette change also invalidates the static title, battery
         * background and bottom navigation, not just the settings list. */
        static theme_id_t last_palette=THEME_COUNT;
        if (last_palette!=theme_get_id()) {
            last_palette=theme_get_id();
            display_repaint=true;
        }
        if (display_repaint) {
            display_repaint=false;
            got_cmd=true;
            cmd=DCMD_REDRAW_ALL;
        }
        if (view!=255 && !display_snapshot()) {
            if (got_cmd) display_repaint=true;
            (void)fpga_service_requests();
            continue;
        }
#endif
#ifdef DISPLAY_PIPELINE
        if (view != 255 && !scope_popup_active() && scope_readout_due()) readout_due = true;
        bool meter_fresh = current_mode == MODE_MULTIMETER && meter_observe();
#endif
        /* Track mode transitions: for SPI3 acquisition warmup, and to
         * invalidate both redraw gates. Entering a screen must always
         * repaint it, even when that screen's own state is unchanged
         * from the last time it was visible. Hoisted above the queue
         * handling (2026-08-13) so a DCMD arriving on the same tick as a
         * mode switch sees an already-invalidated gate. */
        static device_mode_t last_rendered_mode = (device_mode_t)0xFF;
        static uint32_t scope_entered_frame = 0;
        if (current_mode != last_rendered_mode) {
            /* PC11 = meter MUX enable. Stock switches it WITH the mode (HIGH in
             * meter mode, LOW in scope mode); we used to pin it LOW forever, so
             * the meter was dead in every scope build and every USART
             * measurement was taken with the far end switched off. Bench A/B/A
             * 2026-08-17: HIGH -> 276 bytes returned, LOW -> 0, HIGH -> 276. */
            fpga_set_meter_mux(current_mode == MODE_MULTIMETER);
            if (current_mode == MODE_OSCILLOSCOPE) {
                scope_entered_frame = frame;
                ui_popup_overlay_cancel();    /* scope popups are the scope's own */
            }
#ifdef FEATURE_FFT
            /* Leaving the scope while in X-Y: scope_view survives the mode
             * change and scope_render stops running, so restore the offset
             * references here. Coming back into X-Y saves them again. */
            if (current_mode != MODE_OSCILLOSCOPE)
                scope_xy_note_view(false);
#endif
            redraw_gate_invalidate(&scope_gate);
            redraw_gate_invalidate(&siggen_gate);
            if (current_mode != MODE_MULTIMETER) meter_picker_cancel();
            meter_screen_invalidate();
            last_rendered_mode = current_mode;
        }

        /* Check for commands (non-blocking with short timeout for animation).
         * While a modal overlay owns the screen (ui_modal_active), commands
         * are still drained — senders must never block — but dropped instead
         * of rendered: one frame painted here would overdraw the overlay,
         * which is exactly the countdown flicker this flag exists to stop.
         * The overlay owner ends with DCMD_REDRAW_ALL, which repaints
         * everything a dropped command would have. */
#ifndef DISPLAY_PIPELINE
        bool got_cmd = xQueueReceive(xDisplayQueue, &cmd, pdMS_TO_TICKS(50)) == pdTRUE;
#endif
        /* Apply the protected LCD rectangle before any renderer can
         * write into it. Also retry if a queue notification was lost. */
        if (!ui_modal_active && menu_draw()) {
            got_cmd=true;
            cmd=DCMD_REDRAW_ALL;
        }
#ifdef AWG
        if (probe_active()) {
            health_checkin(health_slot_display);
            (void)fpga_service_requests();
            if (!ui_modal_active) probe_draw(xTaskGetTickCount());
            continue;
        }
#endif
        if (settings_app_active()) {
            health_checkin(health_slot_display);
            if (ui_modal_active) continue;
            bool repaint = got_cmd && cmd == DCMD_REDRAW_ALL;
#ifdef DISPLAY_PIPELINE
            if (due || repaint)
#endif
                settings_app_draw(xTaskGetTickCount(), repaint);
            continue;
        }
        if (settings_app_close_if_needed()) {
            got_cmd = true;
            cmd = DCMD_REDRAW_ALL;
        }
#ifdef CAN_LISTEN
        if (cl_active()) {
            health_checkin(health_slot_display);
            if (ui_modal_active || (got_cmd && cmd==DCMD_REDRAW_ALL)) cl_ui_invalidate();
            if (!ui_modal_active) cl_draw();
            continue;
        }
#endif
        const bool layout_changed = scope_layout_service();
#if defined(DISPLAY_PIPELINE) && defined(FEATURE_FFT)
        if (layout_changed || got_cmd) force_readout=true;
        if (layout_changed || (got_cmd && cmd==DCMD_REDRAW_ALL)) spectrum_invalidate();
#endif
        if (got_cmd) {
            if (ui_modal_active)
                cmd = DCMD_NONE_MODAL_DROP;
            switch (cmd) {
            case DCMD_DRAW_SPLASH:
                draw_splash();
                break;
            case DCMD_REDRAW_ALL:
                /* NEVER GATED, deliberately. This is the hard invalidate,
                 * and some of its senders have already scribbled on the
                 * LCD from outside this task — the auto-off warning
                 * is painted inline (input_handler.c) and
                 * relies on REDRAW_ALL to erase it on release. An epoch
                 * comparison cannot see that, so gating here would strand
                 * the overlay on screen. Screens that want cheap,
                 * gate-able repaints send their own DCMD_DRAW_* instead. */
                drawstat_mark_t ra_mark;
                drawstat_begin(&ra_mark);
#ifdef DISPLAY_PIPELINE
                settings_display_invalidate();
#endif
                lcd_clear(theme_get()->background);
                status_bar_invalidate();
                draw_status_bar();
                draw_info_bar();
                g_info_bar_epoch = info_bar_epoch();
                /* Draw current mode's screen */
                if (current_mode == MODE_OSCILLOSCOPE) {
                    scope_render(frame, REDRAW_FULL);
                    redraw_gate_mark(&scope_gate,
                                     scope_ui_epoch(scope_state_get()),
                                     frame, REDRAW_FULL);
                    drawstat_end(DS_REDRAW_ALL, &ra_mark);   /* scope only */
                } else if (current_mode == MODE_MULTIMETER) {
                    meter_screen_invalidate();
                    draw_meter_screen();
                } else if (current_mode == MODE_SIGNAL_GEN) {
                    ui_siggen_full_draws++;
#ifdef AWG
                    aw_invalidate();
#endif
                    uint32_t drawn=siggen_ui_epoch();
                    draw_siggen_screen(frame);
                    redraw_gate_mark(&siggen_gate, drawn,
                                     frame, REDRAW_FULL);
                } else if (current_mode == MODE_SETTINGS) {
                    draw_settings_screen();
                }
                g_screen_painted = true;
                break;
            case DCMD_DRAW_SCOPE:
                /* Always honoured: the sender changed scope state or
                 * raised a popup. Marking the gate stops the periodic
                 * path from immediately repeating the same paint. */
                if (current_mode == MODE_OSCILLOSCOPE) {
                    scope_render(frame, REDRAW_FULL);
                    redraw_gate_mark(&scope_gate,
                                     scope_ui_epoch(scope_state_get()),
                                     frame, REDRAW_FULL);
                }
                break;
            case DCMD_DRAW_METER:
                if (current_mode == MODE_MULTIMETER) {
                    draw_meter_screen();
                    g_screen_painted = true;
                }
                break;
            case DCMD_DRAW_SIGGEN:
#if defined(AWG) && defined(DISPLAY_PIPELINE)
                /* The input task already applied the command. Present the
                 * newest epoch once at the next panel slot, even if this
                 * notification arrived between refreshes. */
                break;
#else
                if (current_mode == MODE_SIGNAL_GEN) {
                    if (siggen_gate.primed &&
                        siggen_ui_epoch() == siggen_gate.drawn_epoch) {
                        ui_siggen_skipped++;
                        break;
                    }
                    ui_siggen_full_draws++;
                    draw_siggen_screen(frame);
                    redraw_gate_mark(&siggen_gate, siggen_ui_epoch(),
                                     frame, REDRAW_FULL);
                    g_screen_painted = true;
                }
                break;
#endif
            case DCMD_DRAW_SETTINGS:
                if (current_mode == MODE_SETTINGS) {
                    draw_settings_screen();
                    g_screen_painted = true;
                }
                break;
            case DCMD_DRAW_STATUS_BAR:
                draw_status_bar();
                break;
#ifdef FEATURE_FFT
            case DCMD_DRAW_FFT:
                if (current_mode == MODE_OSCILLOSCOPE) {
                    scope_render(frame,REDRAW_FULL);
                    redraw_gate_mark(&scope_gate,
                                     scope_ui_epoch(scope_state_get()),
                                     frame, REDRAW_FULL);
                }
                break;
#endif
            default:
                break;
            }
        }

        /* Check in with health monitor */
        health_checkin(health_slot_display);

#ifndef EMULATOR_BUILD
        if (fpga_service_requests()) {
            scope_entered_frame = frame;
        }
#endif

        /* Periodic redraws for active modes.
         *
         * All modes receive explicit redraws via queue commands above
         * (DCMD_DRAW_SCOPE, DCMD_DRAW_SIGGEN, etc.) when button presses
         * or data events require it. The code below only handles cases
         * that need continuous or periodic updates beyond those events.
         *
         * Before the meter fix (2026-04-04), scope and siggen both
         * redrew unconditionally every 50ms tick, causing visible
         * flicker from the full-area lcd_fill_rect + repaint sequence.
         * The meter was gated then; scope and siggen were gated on
         * 2026-08-13 (B2) via redraw_gate.h — see the epoch functions
         * above. All three data modes are now gated the same way.
         *
         * ui_modal_active suppresses this whole section: while the shutdown
         * countdown (or any future modal) owns the screen, a live scope
         * would otherwise overdraw it within one 50 ms tick — the "flashing
         * countdown" bug (2026-08-20). Acquisition heartbeats pause with it;
         * three seconds of paused re-arm is harmless and resumes on the
         * DCMD_REDRAW_ALL that ends every modal. */
        if (ui_modal_active) {
            frame++;
            continue;
        }
        {
#ifdef DISPLAY_PIPELINE
            if (!due) { input_guide_draw(); continue; }
#endif
            uint32_t ib = info_bar_epoch();
            if (ib != g_info_bar_epoch) {
                draw_info_bar();
                g_info_bar_epoch = ib;
            }
        }
        if (current_mode == MODE_OSCILLOSCOPE) {
            const scope_state_t *ss_anim = scope_state_get();
            /* Collapse fast pan repeats to the newest position at the next
             * presentation. STOP has no periodic redraw of its own. */
            if (scope_pan_pending() && !layout_changed) {
                scope_render(frame, scope_incremental_available(ss_anim)
                                   ? REDRAW_INCREMENTAL : REDRAW_FULL);
                input_guide_draw();
                continue;
            }
            /* The softkey bar came or went. In the time view it covers the
             * plot, so showing it is just drawing it; every other change
             * repaints the plot. Outside `running`: a stopped scope's bar
             * must go away too. DCMD_REDRAW_ALL has already done all this. */
            if (layout_changed && !(got_cmd && cmd == DCMD_REDRAW_ALL)) {
                draw_info_bar();
                g_info_bar_epoch = info_bar_epoch();
                if (scope_bars_shown() && scope_view == SCOPE_VIEW_TIME) {
                    scope_ui_strip_refresh();
                } else {
                    const redraw_action_t act = scope_incremental_available(ss_anim)
                                                ? REDRAW_INCREMENTAL : REDRAW_FULL;
                    scope_render(frame, act);
                    redraw_gate_mark(&scope_gate, scope_ui_epoch(ss_anim), frame, act);
                }
            }
            /* Mask pass/fail readout (badge row 2, below the live band): its
             * own epoch, like the info bar, so a counter never sits stale
             * waiting for a full repaint. Time view only -- the slot belongs
             * to the time-view badge layout. */
            {
                static uint32_t g_mask_slot_epoch;
                uint32_t me = scope_mask_epoch();
#ifdef FEATURE_FFT
                const bool time_view = (scope_view == SCOPE_VIEW_TIME);
#else
                const bool time_view = true;
#endif
                if (me != g_mask_slot_epoch && time_view) {
                    scope_ui_mask_slot_refresh();
                    g_mask_slot_epoch = me;
                }
            }
#ifndef EMULATOR_BUILD
#ifndef DISPLAY_PIPELINE
            {
                static uint32_t g_badge_gen;
                const uint32_t gen = fpga_acq_frame_generation();
                if (ss_anim->running && (frame % 5) == 2 && (frame % 7) != 0
                    && (frame - scope_entered_frame) >= 10
                    && (gen & 1u) == 0u && gen != g_badge_gen
                    && fpga_data_ready() && !scope_popup_active()) {
                    drawstat_mark_t sm;
                    drawstat_begin(&sm);
                    scope_ui_strip_refresh();
                    drawstat_end(DS_STRIP, &sm);
                    g_badge_gen = gen;
                }
            }
#endif
#endif
            if (ss_anim->running) {
                /* ── Scope heartbeat / acquisition re-arm ───────────
                 * Keep the existing warmup and cadence for now, but use the
                 * stock-like cmd-3 path instead of a bare SPI trigger. That
                 * re-applies timebase state before each queued read, matching
                 * the live shell experiments more closely. */
#ifndef EMULATOR_BUILD
                if ((frame - scope_entered_frame) >= 10 /* 500ms warmup */
                    && (frame % 7) == 0
                    && fpga.initialized) {
                    fpga_scope_heartbeat();
                }
#endif

                /* Redraw decision (B2, 2026-08-13).
                 *
                 * Previously: popup OR new SPI3 data OR an unconditional
                 * 1 s tick. The 1 s arm repainted a settled screen once a
                 * second forever, and the data arm ran the full
                 * clear-and-repaint at the capture rate in every view the
                 * live compositor cannot serve — the flash observed on
                 * the bench 2026-08-12.
                 *
                 * Now: redraw_gate_step() picks between skipping, the
                 * flicker-free compositor (unthrottled, so the live trace
                 * still updates at the capture rate) and a rate-capped
                 * full repaint, using an epoch over everything the screen
                 * renders. Rendering pass note (2026-08-12) still holds:
                 * the full clear-then-redraw path stays for popups (they
                 * overwrite the band and need erasing afterward), cursors
                 * (drawn only by the full path), the demo/pre-data state,
                 * and all button-driven DCMD redraws. */
#ifdef DISPLAY_PIPELINE
                static uint32_t last_id;
                bool new_data=display_capture_id()!=last_id;
                last_id=display_capture_id();
#else
                static uint16_t last_spi3_ok = 0;
                uint16_t spi3_now = fpga.spi3_ok_count;
                bool new_data = (spi3_now != last_spi3_ok);
                last_spi3_ok = spi3_now;
#endif

                redraw_query_t q;
                q.frame            = frame;
                q.epoch            = scope_ui_epoch(ss_anim);
                /* A live popup counts as new data so the compositor runs on
                 * every 50 ms tick while it is up. POPUP_DURATION is measured
                 * in DRAWS, and on the incremental path draws follow capture,
                 * so a quiet input would otherwise stretch a 500 ms popup to
                 * ten seconds. This keeps the popup on wall-clock without
                 * reintroducing a single full repaint. */
                q.new_data         = new_data || scope_popup_active();
                q.incremental_ok   = scope_incremental_available(ss_anim);
                /* Only the full path can show a popup when the compositor is
                 * unavailable (demo trace, cursors on, FFT views). When it IS
                 * available the popup rides along as an overlay, so forcing
                 * here would reinstate exactly the flashing this replaced. */
                q.force            = scope_popup_active() && !q.incremental_ok;
                /* Both of these genuinely produce new pixels every tick
                 * from `frame` alone: the synthetic demo waveform (only
                 * drawn before the first real sample) and the
                 * persistence overlay (which decays once per draw). */
                /* X-Y draws its own phosphor decay every frame, so it must
                 * tick at the fast floor (200 ms) rather than the 1 s anim
                 * cadence — otherwise the trail fades in visible 1 s steps. */
                q.animating        = (SCOPE_DEMO_REACHABLE && !scope_acquisition_ready())
                                     || persist_enabled
                                     || scope_view == SCOPE_VIEW_XY;
                q.full_min_frames  = SCOPE_FULL_MIN_FRAMES;
                q.anim_tick_frames = (scope_view == SCOPE_VIEW_XY)
                                     ? SCOPE_FULL_MIN_FRAMES
                                     : SCOPE_ANIM_TICK_FRAMES;
                q.idle_tick_frames = q.incremental_ok ? SCOPE_IDLE_LIVE_FRAMES
                                                      : SCOPE_IDLE_FULL_FRAMES;

#ifdef DISPLAY_PIPELINE
                /* The presenter already enforces a deadline. Cursor and
                 * pre-data clears retain their old floor. Keep the final
                 * single/mask record current even when no further IRQ comes. */
                if (scope_view!=SCOPE_VIEW_TIME) q.full_min_frames=0;
                if (scope_view!=SCOPE_VIEW_TIME || display_trace==TRACE_PERSIST)
                    q.new_data=true;
                if (got_cmd && (cmd==DCMD_REDRAW_ALL || cmd==DCMD_DRAW_SCOPE ||
                                cmd==DCMD_DRAW_FFT)) { input_guide_draw(); continue; }
#endif
                redraw_action_t act = redraw_gate_step(&scope_gate, &q);
                if (act == REDRAW_SKIP)
                    ui_scope_skipped++;
                else
                    scope_render(frame, act);
            } else if (scope_popup_active()
#ifdef FEATURE_FFT
                       && scope_view == SCOPE_VIEW_TIME
#endif
                       ) {
                /* Stopped, nothing above redraws, and the popup is counted in
                 * draws: "STOP" used to cover the trace until RUN. Count it
                 * here, then repaint the held record once, without the box. */
                scope_popup_overlay_tick();
                if (!scope_popup_active()) {
                    scope_render(frame, REDRAW_FULL);    /* keeps the STOP label */
                    redraw_gate_mark(&scope_gate, scope_ui_epoch(ss_anim), frame, REDRAW_FULL);
                }
            }
#ifdef DISPLAY_PIPELINE
            if (readout_due && !scope_popup_active()) aux_readout();
#endif
        } else if (current_mode == MODE_SIGNAL_GEN) {
#if defined(RESIDENT) && defined(CH1_STREAM) && !defined(SDR_GUEST)
            /* The USB burst changes state independently of the UI epoch. */
            static bool tx_visible;
            bool tx = gen_fsk_active();
            if (
#ifdef AWG
                !menu_current().root &&
                (!siggen_gate.primed || siggen_gate.drawn_epoch!=siggen_ui_epoch() || tx!=tx_visible)
#else
                tx != tx_visible
#endif
            ) {
                tx_visible = tx;
                uint32_t drawn=siggen_ui_epoch();
                draw_siggen_screen(frame);
                redraw_gate_mark(&siggen_gate,drawn,frame,REDRAW_FULL);
                g_screen_painted=true;
                ui_siggen_full_draws++;
            }
#endif
        } else if (current_mode == MODE_MULTIMETER) {
            /* Redraw the meter when the visible reading changes, when the
             * submode changes, or when a debug/animated panel explicitly
             * needs a heartbeat. Rejected frames still advance raw counters,
             * but they must not clear/repaint the LCD. */
            static uint32_t last_meter_update = 0xFFFFFFFFu;
            static uint32_t last_meter_frame  = 0;
            static uint8_t  last_meter_submode = 0xFFu;
            uint32_t uc = meter_reading.display_update_count;
            bool auto_select_running = meter_autoselect_is_running();
            bool submode_changed = (meter_submode != last_meter_submode);
            /* Big patches changed glyphs. Show the newest reading on the
             * next tick. Keep the 4 Hz cap for the more expensive views. */
            bool enough_time = meter_layout == METER_LAYOUT_BIG ||
#ifdef DISPLAY_PIPELINE
                               meter_layout == METER_LAYOUT_CHART ||
                               meter_layout == METER_LAYOUT_STATS ||
#endif
                               (frame - last_meter_frame) >= 5;
            bool periodic_due = meter_screen_needs_periodic_redraw() &&
                                ((frame - last_meter_frame) >= 20);
            /* The dedicated BUZ line can change between resistance frames. */
            bool tone_changed = meter_submode == 7 && meter_continuity_fast() &&
                                continuity_buzzer_pc3_active() != (meter_screen_last_continuity_flash != 0);
            bool needs_draw = meter_picker_needs_refresh() ||
                (!meter_picker_active() && (tone_changed || submode_changed ||
#ifdef DISPLAY_PIPELINE
                 (meter_fresh && enough_time) ||
#endif
                 ((uc != last_meter_update) && enough_time) ||
                 periodic_due));
            if (!auto_select_running && needs_draw) {
                draw_meter_screen();
                last_meter_update = meter_screen_last_reading_display_update;
                last_meter_frame  = frame;
                last_meter_submode = meter_submode;
                g_screen_painted = true;
            }
        }

        /* Popups outside the scope (softkey UI P0, findings F15/F20): drawn
         * over the screen, re-drawn after any repaint, and the screen
         * repainted under them when they expire. */
        if (current_mode != MODE_OSCILLOSCOPE) {
            if (ui_popup_overlay_service(g_screen_painted) == 2) {
                if (current_mode == MODE_MULTIMETER) {
                    /* The popup overwrote pixels the Big view would retain. */
                    if (meter_layout != METER_LAYOUT_LIMITS)
                        meter_screen_invalidate();
                    draw_meter_screen();
                } else if (current_mode == MODE_SIGNAL_GEN) {
#ifdef AWG
                    aw_invalidate();
#endif
                    uint32_t drawn=siggen_ui_epoch();
                    draw_siggen_screen(frame);
                    redraw_gate_mark(&siggen_gate, drawn,
                                     frame, REDRAW_FULL);
                } else if (current_mode == MODE_SETTINGS) {
#ifdef DISPLAY_PIPELINE
                    settings_display_invalidate();
#endif
                    draw_settings_screen();
                }
            }
        }
#ifdef CH1_STREAM
        if (stream_active()) {
            static uint32_t stream_status_tick;
            if (xTaskGetTickCount()-stream_status_tick>=250u) {
                stream_status_tick=xTaskGetTickCount();
                draw_settings_screen();
            }
        }
#endif
        input_guide_draw();
        g_screen_painted = false;

        frame++;
    }
}

/*
 * Input Task (Priority 4 — highest user task, matches original firmware)
 *
 * Receives debounced snapshots or synthetic taps and delegates to input_keys() for
 * all action logic.
 *
 * The old GPIO polling code was replaced after hardware testing confirmed
 * the buttons use a bidirectional 4x3 matrix requiring active scanning.
 * See: reverse_engineering/analysis_v120/button_map_confirmed.md
 */
#ifdef EMULATOR_BUILD
/* Emulator key mailbox: Renode has no model of the 4x3 key matrix, so a host
 * script writes a button id + 1 here (`sysbus WriteByte <&g_emu_key> n`) and
 * the input task queues it like the `btn` shell command (input_inject_button). */
volatile uint8_t g_emu_key __attribute__((used)) = 0;
#endif

static void vInputTask(void *pvParameters)
{
    (void)pvParameters;
    button_scan_start();

    for (;;) {
        key_event_t event;
#ifdef EMULATOR_BUILD
        if (g_emu_key != 0u) {
            const uint8_t k = (uint8_t)(g_emu_key - 1u);
            g_emu_key = 0u;
            /* Only real buttons: 1 would queue BTN_NONE and anything past
             * BTN_POWER an id no handler knows (review of #63). */
            if (k > (uint8_t)BTN_NONE && k <= (uint8_t)BTN_POWER)
                (void)input_inject_button((button_id_t)k);
        }
#endif

        uint32_t key_tick = xTaskGetTickCount();
        uint32_t wait = input_key_wait(key_tick);
#ifdef AWG
        if (aw_live.edge) wait=1;
#endif
#ifdef STREAM_BITMAP
        /* Keep the idle input timeout clear of the 500 ms health timer.
         * Real button transitions still wake the queue immediately. */
        if (display_owns_status && wait==100 && (key_tick+wait)%500u==0)
            wait-=5u;
#endif
        bool got = xQueueReceive(xInputQueue, &event, wait) == pdTRUE;
#ifdef AWG
        aw_ui_tick();
#endif
        uint16_t held;
#ifdef CH1_STREAM
        guard_service();
#endif
        if (button_scan_recover(&held)) input_key_resync(held, xDisplayQueue);
        else input_keys(got ? &event : NULL, xTaskGetTickCount(), xDisplayQueue);

#ifdef METER_LOG
        extern void input_meter_remote(QueueHandle_t dq, bool local);
        input_meter_remote(xDisplayQueue,got);
#endif
        /* Auto power-off: countdown for the last 30 s, then off. */
#ifdef CH1_STREAM
#ifdef CAN_LISTEN
        if (cl_active()) (void)input_auto_off_activity(xDisplayQueue);
        else
#endif
#ifdef METER_LOG
        if (meter_log_active()) (void)input_auto_off_activity(xDisplayQueue);
        else
#endif
        if (stream_active()) (void)input_auto_off_activity(xDisplayQueue);
        else
#endif
        {
            save_audio(false);
            input_auto_off_service(xDisplayQueue);
        }

        /* Check in with health monitor */
        health_checkin(health_slot_input);
    }
}

/* scope_cal's probe source: the channel's probe setting as a factor. */
static float probe_factor_from_state(uint8_t ch)
{
    const scope_state_t *ss = scope_state_get();
    const channel_state_t *c = (ch == 2u) ? &ss->ch2 : &ss->ch1;
    return (c->probe == PROBE_10X) ? 10.0f : 1.0f;
}

/* Bench/test injection: post a press into the SAME queue the TMR3 key scan
 * feeds, so everything downstream of the physical scan (the 15/15 matrix is
 * hardware-confirmed) runs exactly as for a real press. Used by the shell's
 * `btn` command; returns false if the queue is full or not yet created. */
bool input_inject_button(button_id_t b)
{
    return button_scan_inject((uint8_t)b);
}

/* The full repaint a MODE press ends with, for code that changes
 * current_mode some other way (the shell's `mode`). Without it the status
 * bar is never cleared: it only clears itself after status_bar_invalidate(),
 * and the scope's readout stayed under "METER". */
bool ui_request_redraw_all(void)
{
    uint8_t cmd = DCMD_REDRAW_ALL;
    if (xDisplayQueue == NULL) return false;
    return xQueueSend(xDisplayQueue, &cmd, 0) == pdTRUE;
}

static void update_status(unsigned periods)
{
    uptime_seconds+=periods;
    battery_update(periods);
    static bool warned;
    if (battery_is_critical() && !battery_is_charging()) {
        if (!warned) audio_cue(FX_BATTERY);
        warned=true;
    } else if (battery_is_charging() || battery_percent()>15) warned=false;
    uint8_t cmd = DCMD_DRAW_STATUS_BAR;
    /* Zero timeout is intentional: timer service task is highest priority,
     * so blocking here would stall all timers including the health check.
     * A dropped status bar update is harmless — the next one catches up. */
    xQueueSend(xDisplayQueue, &cmd, 0);
}

static void vOneSecondTimerCallback(TimerHandle_t xTimer)
{
    (void)xTimer;
    update_status(1);
}

/*
 * Health check timer — runs every 500ms
 *
 * Checks liveness and requests a separate stack diagnostic.
 * Only feeds the watchdog if everything is OK.
 */
#if defined(RESIDENT) && !defined(SDR_GUEST)
#include "resident.h"
static bool trial_ready;
#endif
static void vHealthCheckCallback(TimerHandle_t xTimer)
{
    (void)xTimer;
#if defined(RESIDENT) && !defined(SDR_GUEST)
    rs_health(trial_ready);
#endif
    health_check();
}

/* ═══════════════════════════════════════════════════════════════════
 * Main
 * ═══════════════════════════════════════════════════════════════════ */

#ifdef RESIDENT
#include "resident.h"
#endif
#ifdef RS3_CAN
#include "rs3_can.inc"
#endif
int main(void)
{
#ifdef EMULATOR_BUILD
    system_core_clock = 240000000;
    *(volatile uint32_t *)0x40021014 = 0x00000114;
    *(volatile uint32_t *)0x40021018 = 0x0000FFFD;
    *(volatile uint32_t *)0x4002101C = 0x3FFFFFFF;
#else
    /* Power hold (MUST be first!). POWER held, or any reset that is not a
     * plain power-on: PC9 HIGH right away, as before. A power-on with POWER
     * up means USB switched us on, and our own power-off asks for the same:
     * PC9 stays LOW and the charge screen runs once the LCD is up. See
     * drivers/power.h. */
#ifdef RESIDENT
    uint32_t reset_cause=CRM->ctrlsts;
#endif
#ifdef RS3_MANAGER
    power_boot_t boot_mode=power_boot_decide();
    rs3_start(reset_cause,boot_mode);
#elif defined(RS3)
    power_boot_t boot_mode=(power_boot_t)RS3_STATE->power;
    rs_dispatch(RS3_STATE->cause);
#else
    power_boot_t boot_mode = power_boot_decide();
#endif
#if defined(RESIDENT) && !defined(RS3)
    theme_init(THEME_DARK_BLUE);
    rs_dispatch(reset_cause);
#endif

    /* Set VTOR. Normal build runs at 0x08004000 under our HID bootloader;
     * GUEST_BUILD runs at 0x08007000 under the FNIRSI stock bootloader (unit #2). */
#ifdef GUEST_BUILD
#ifdef RESIDENT
    extern uint8_t _resident_base[];
    SCB->VTOR=(uintptr_t)_resident_base;
#else
    SCB->VTOR = FLASH_BASE | 0x7000;
#endif
#else
    SCB->VTOR = FLASH_BASE | 0x4000;
#endif

    /* Check if previous run requested DFU reboot (magic word in RAM).
     * RAM persists across soft reset, so the magic word survives. */
    dfu_check_magic();

    /* NOTE: Boot button DFU check (dfu_check_boot_button) is disabled for now.
     * PC8 (POWER) reads LOW during power-on since it's the same button that
     * turns the device on, causing false DFU entry. Need a different trigger
     * (e.g., MENU + POWER combo, or long-hold detection with LCD feedback).
     * For now, use Settings > Firmware Update for software DFU entry. */

    /* NOTE: EOPB0 must be set to 0xFE (224KB SRAM) via DFU option bytes
     * before this firmware will work. See eopb0_setup.c or use:
     *   dfu-util -a 1 -d 2e3c:df11 -s 0x1FFFF800 -D option_bytes48.bin */

    /* Feed watchdog early — IWDG may still be running from previous boot
     * (it can't be stopped once started, survives system reset) */
    wdt_counter_reload();

    /* Arm the RTT console before anything else can want to print. Costs a few
     * hundred cycles and no peripheral, so it is safe this early — and it means
     * boot-time output is captured even if the device later hangs. */
    rtt_init();

    /* Enable the configurable fault handlers and clear stale CFSR bits before
     * anything can fault. Also recovers the record from a previous boot, which
     * survives reset in .noinit — the point of the whole exercise for a fault
     * that only shows up ~55s in. */
    fault_init();

    /* Clock init to 240MHz */
    system_clock_config();

    wdt_counter_reload();

    /* Enable peripheral clocks */
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOD_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOE_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_XMC_PERIPH_CLOCK, TRUE);

#if FPGA_WARM_HANDOFF_TEST
    /* Warm-handoff round 2: drive the FPGA control pins to stock's scope-run
     * posture as EARLY as possible (right after the GPIO clocks) to minimise
     * the float window. Round 1 left these floating through ~2 s of init, which
     * knocked the FPGA out of continuous-capture; we caught one buffer then it
     * went idle. Restore PC6(SPI-en)=HIGH, PB11(active)=HIGH, PC11(meter mux)=LOW
     * (scope posture) before anything else. See docs/fpga_warm_handoff_test.md. */
    GPIOC->cfglr = (GPIOC->cfglr & ~(0xFu << 24)) | (0x3u << 24); /* PC6 PP 50MHz */
    GPIOC->scr   = (1u << 6);                                     /* PC6 HIGH */
    GPIOB->cfghr = (GPIOB->cfghr & ~(0xFu << 12)) | (0x3u << 12); /* PB11 PP 50MHz */
    GPIOB->scr   = (1u << 11);                                    /* PB11 HIGH */
    GPIOC->cfghr = (GPIOC->cfghr & ~(0xFu << 12)) | (0x3u << 12); /* PC11 PP 50MHz */
    GPIOC->clr   = (1u << 11);                                    /* PC11 LOW (scope) */
#endif

    /* PB8 = LCD backlight — configured as output but held LOW (dark) until
     * the panel has been initialized and the first frame painted. Raising it
     * here used to light the ST7789V's uninitialized GRAM for the entire LCD
     * init window (~0.7 s of visible static at every boot). The pin floats
     * during the bootloader, so drive it LOW explicitly for a deterministic
     * dark panel; it goes HIGH right after draw_splash() below. */
    GPIOB->cfghr = (GPIOB->cfghr & ~(0xF << 0)) | (0x3 << 0); /* PB8 push-pull 50MHz */
    GPIOB->clr = (1 << 8);
#endif

    /* Initialize battery ADC (PB1) */
    battery_adc_init();

    wdt_counter_reload();

#ifndef RESIDENT
    theme_init(THEME_DARK_BLUE);
#endif

    /* Initialize oscilloscope state */
    scope_state_init(scope_state_get());
    /* Probe 1X/10X scales every volts readout through scope_cal (one
     * application point); scope_state stays its one home. */
    scope_cal_set_probe_source(probe_factor_from_state);
#if defined(CH1_STREAM) && !defined(EMULATOR_BUILD)
    scope_cal_bind_unit((const volatile uint32_t *)0x1FFFF7E8u);
#endif

#if defined(RS3_RADIO) || defined(RS3_CAN)
    startup_mode_load();
    uint32_t prefs=menu_pref_read(PREF_SCOPE);
    if(!rs_session_theme() && menu_valid(PREF_SCOPE,prefs)) theme_set(prefs&3);
#endif
    lcd_init();

    wdt_counter_reload();

#ifndef EMULATOR_BUILD
    /* Switched on by USB, or switched off while on USB: sit on the charge
     * screen with the battery path released until POWER is held, then latch
     * and boot as if POWER had started us. Nothing below has run yet (no
     * FPGA, no USB, no scheduler), which is what an "off" unit should be. */
    if (boot_mode == POWER_BOOT_CHARGE) {
        charge_screen_run(power_boot_after_poweroff());
        power_latch_on();
    }
#endif

    /* First frame, then light the backlight. Painting before PB8 goes HIGH is
     * what eliminates the boot static (uninitialized GRAM was visible from
     * the moment the backlight rose until the display task's first draw).
     * Drawing the splash HERE — not in the display task — also means the
     * multi-second FPGA config sequence below runs behind the logo instead of
     * behind garbage. The display task takes over rendering from this point. */
#ifdef RS3_CAN
    can_start();
    for(;;) {}
#elif defined(SDR_GUEST)
    extern void radio_start(void);
    radio_start();
    for (;;) {}
#else
    draw_splash();
#ifndef EMULATOR_BUILD
    GPIOB->scr = (1 << 8);  /* PB8 = backlight ON, panel already showing splash */
#endif

#if CAL_DUMP_MODE
    /* `make guest-caldump` only. Reports MCU flash 0x08006000..0x08006FFF —
     * the saved-config sector that is stock's candidate home for per-device
     * calibration, and which nobody has ever read on any unit because RDP
     * blocks external debuggers (the CPU can read its own flash fine).
     *
     * Deliberately placed here: the LCD and backlight are up, and NOTHING
     * else has run — no FPGA init, no flash_fs, no settings store, no
     * scheduler. It never returns. A diagnostic image should do one thing,
     * and this one is read-only. See src/util/cal_dump.h. */
    cal_dump_run();
#endif

    /*
     * FFT engine is initialized ON DEMAND when user enters FFT view
     * (via BTN_PRM in input_handler.c). This keeps the 88KB shared
     * memory pool free for other features until actually needed.
     */

#ifndef EMULATOR_BUILD
    /* Initialize signal generator and DAC hardware */
    {
        extern void dac_output_init(void);
        dac_output_init();

        siggen_config_t sg_cfg;
        sg_cfg.waveform       = SIGGEN_SINE;
        sg_cfg.frequency_hz   = 1000.0f;
        sg_cfg.amplitude_vpp  = 3.3f;
        sg_cfg.offset_v       = 0.0f;
        sg_cfg.duty_cycle_pct = 50;
        sg_cfg.output_enabled = false;
        siggen_init(&sg_cfg);
    }
#endif

    /* Initialize meter data parser */
    meter_data_init();
    meter_voltage_wave_init();
    startup_mode_load();
    /* Settings > Startup on Boot decides the first screen, except in a stock
     * warm-handoff image (guest-warmtest*): there stock left the FPGA armed in
     * scope posture and the scope screen is the bench readout, so it always
     * boots into the scope. A build that configures the FPGA itself
     * (FPGA_CONFIG_B / FPGA_CONFIG_A_HWSPI: guest-coldtrace and its variants,
     * the release image) used to inherit that through FPGA_WARM_HANDOFF_TEST
     * and ignored the setting; switching to the meter later is the same
     * transition, so booting into it is too. */
#if FPGA_WARM_HANDOFF_TEST && !FPGA_CONFIG_B && !FPGA_CONFIG_A_HWSPI
    current_mode = MODE_OSCILLOSCOPE;
#else
    current_mode = startup_target_mode();
#endif

    /* Factory calibration boundary: initialize the W25Q wrapper, then
     * leave the calibration mirror unloaded. Stock evidence has not
     * recovered a host-readable DMM factory-calibration file or H2/SPI3
     * apply proof, so this path deliberately fails closed instead of
     * consuming invented filenames or low-voltage coefficients. */
    (void)flash_fs_init();
    (void)flash_fs_load_factory_cal();

#ifndef EMULATOR_BUILD
    /* Initialize FPGA communication (USART2 + SPI3 + boot sequence).
     * Must happen after clock init and GPIO clocks are enabled.
     * Sends boot commands, configures SPI3 Mode 3, performs handshake,
     * sets PB11 HIGH (FPGA active mode) and PC6 HIGH (SPI enable). */
    /* Initialize USB CDC debug shell (HICK 48MHz clock + CDC class).
     * Must happen after clock init. Enables USB pull-up so device
     * appears on the bus immediately — the debug task handles data
     * once the scheduler starts. */
    usb_debug_init();
#ifdef RESIDENT
    rs_prepare();
#endif
#ifdef STREAM_BITMAP
    unsigned image=stream_boot_image();
#endif

    wdt_counter_reload();
    fpga_init();
    wdt_counter_reload();
#endif

    /* User settings: bind the W25Q region layer, load the newest saved record
     * (or defaults) and apply it to live UI state. Never fails in a way main()
     * has to handle — no storage, or a corrupt/foreign record, simply means
     * defaults. See settings_store.h.
     *
     * POSITION IS DELIBERATE, and it is the one thing to re-check if the cold
     * boot ever regresses. It must come AFTER:
     *   - flash_fs_init(), whose mutex and raw SPI2 primitives it uses;
     *   - theme_init() / scope_state_init(), whose defaults it overwrites;
     *   - fpga_init(), because this is the first code in this firmware's
     *     history to drive SPI2 (and PB12/CS) before the scheduler, and the
     *     FPGA config sequence right above it is bench-validated and fragile.
     *     Keeping it downstream leaves that sequence's electrical environment
     *     exactly as it was validated.
     * And BEFORE the fpga_request_meter_mode(meter_submode) call below, which
     * consumes the restored meter submode, and before the display task exists. */
    settings_store_init();
    settings_menu_restore();
#ifdef CH1_STREAM
    /* Never restore an old selector from persistent settings on boot. */
    meter_submode=0;
#endif

#if defined(CAL_BACKUP_AUTO_RESTORE) && CAL_BACKUP_AUTO_RESTORE
    /* OFF by default. Manual `cal restore` is the primary path. Even when built
     * in, this only acts when the live MCU cal page reads blank/zeroed AND a
     * valid W25Q backup exists — a programmed page is never overwritten
     * automatically (cal_backup_should_auto_restore). Placed after
     * settings_store_init() so the W25Q region layer is bound. */
    (void)cal_backup_maybe_auto_restore();
#endif

    /* settings_store_init() just restored scope_state.timebase_idx. Push it at
     * the FPGA so the axis label and the actual sample rate agree — without
     * this the restore silently undoes the reconcile inside fpga_init(), which
     * is exactly what the 2026-08-19 bench run showed (reconcile reported
     * "pulled", display still read 0x0A). Must stay AFTER the restore and
     * BEFORE fpga_create_tasks(), which is the point the acquisition task
     * could start using SPI3. */
#ifndef EMULATOR_BUILD
    fpga_reconcile_timebase_after_arm();
    /* Same reconcile for the vertical axis: fpga_init() applied the frontend
     * relays before the restore, so push the restored vdiv indices out too
     * (EXP-19, 2026-08-20). */
    fpga_reconcile_frontend_after_arm();
    /* And the trigger level: the arm burst's 0xAD sits above any mid-scale
     * signal, so PC0 never completes a capture (EXP-41, 2026-09-14). */
    fpga_reconcile_trigger_after_arm();
#ifdef STREAM_BITMAP
    bool image_ok=stream_check_boot(image==IMAGE_USB);
#ifdef RESIDENT
    trial_ready=image_ok;
#endif
    if (!image_ok || image!=IMAGE_NORMAL) {
        current_mode=MODE_SETTINGS;
#ifdef CAN_IMAGE
        if (image==IMAGE_CAN) {
            if (!image_ok) rs_reset(RS_CAN_RETURN);
            cl_enter();
            if (!cl_active()) rs_reset(RS_CAN_RETURN);
        } else if (image==IMAGE_CAN_RETURN && image_ok) menu_modes(DEST_CAN);
        else
#endif
        if (!image_ok) stream_boot_failed();
        else if (image==IMAGE_USB) stream_enter();
        else menu_modes(DEST_STREAM);
    }
#endif
#endif

    /* Create queues */
    xDisplayQueue = xQueueCreate(20, sizeof(uint8_t));
    xInputQueue   = xQueueCreate(15, sizeof(key_event_t));

    continuity_buzzer_init();

    /* Initialize button matrix scan driver (TMR3 ISR at nominal 1 kHz).
     * This replaces the old passive GPIO reads that didn't work on hardware.
     * The driver handles all GPIO config for the 4x3 matrix + 3 passive pins. */
    button_scan_init(xInputQueue);

    /* Create tasks */
    xTaskCreate(vDisplayTask, "display", 768, NULL, 1, &xDisplayTaskHandle);
    drawstat_watch(xDisplayTaskHandle);      /* `ui drawstat` away column */
#ifdef AWG
    /* Library validation and formatted previews share the input task. */
    xTaskCreate(vInputTask,   "key",     512, NULL, 4, &xInputTaskHandle);
#else
    xTaskCreate(vInputTask,   "key",     384, NULL, 4, &xInputTaskHandle);
#endif

    /* Register tasks with health monitor */
    health_slot_display = health_register("display", xDisplayTaskHandle);
    health_slot_input   = health_register("key",     xInputTaskHandle);

#ifndef EMULATOR_BUILD
    /* Create FPGA communication tasks (USART TX/RX + SPI3 acquisition).
     * These match the stock firmware's dvom_TX, dvom_RX, and fpga tasks. */
    fpga_create_tasks();

    /* Create USB debug shell task (CDC virtual serial port).
     * Priority 2 — above display (1) but below input (4) and FPGA tasks. */
    usb_debug_create_task();
    continuity_buzzer_create_task();
    audio_cue(FX_START);
    meter_autoselect_create_task();
#ifdef DISPLAY_PIPELINE
    scope_timing_init();
#endif

    if (current_mode == MODE_MULTIMETER) {
        /* As the mode key does it (input_handler.c, BTN_MENU): the meter
         * poll task runs the transition once the scheduler is up. It cannot
         * run inline here in any build: the queue and task creates above
         * leave BASEPRI at configMAX_SYSCALL_INTERRUPT_PRIORITY until the
         * scheduler starts, which masks the USART2 IRQ (priority 5), so the
         * meter SoC's wake would sit out FPGA_METER_SOC_WAKE_TIMEOUT_MS with
         * nothing received. The coldtrace images have requested it this way
         * since #119; the plain build still ran it inline until #128. In the
         * coldtrace images the display task's first pass also raises PC11
         * and USART2, which those builds keep off until meter entry. */
        fpga_request_meter_mode(meter_submode);
    } else {
        fpga_enter_scope_mode();
    }
#endif

    /* At D=2 the FPGA produces a bank every 81.92 us. Battery conversion,
     * key timeout and both software timers used to coincide each second,
     * preempting SPI for over 400 us. Leave health at its usual priority. */
#ifdef STREAM_BITMAP
    display_owns_status=stream_active();
    if (!display_owns_status)
#endif
    {
        TimerHandle_t xSecTimer = xTimerCreate(
            "1sec", pdMS_TO_TICKS(1000), pdTRUE, NULL, vOneSecondTimerCallback);
        if (xSecTimer != NULL)
            xTimerStart(xSecTimer, 0);
    }

    /* Create 500ms health check timer — monitors tasks + feeds watchdog */
    TimerHandle_t xHealthTimer = xTimerCreate(
        "health", pdMS_TO_TICKS(500), pdTRUE, NULL, vHealthCheckCallback);
    if (xHealthTimer != NULL) {
        xTimerStart(xHealthTimer, 0);
    }

    /* Boot validation: tell the bootloader we started successfully.
     * Clears the boot attempt counter so we won't enter safe mode on
     * next reset. Must be called after LCD init and task creation —
     * if we got here, the firmware is healthy. */
    boot_validate();

    /* Initialize watchdog LAST — after all tasks and timers are running.
     * Once enabled, the FWDGT cannot be stopped (hardware limitation).
     * Skipped in GUEST_BUILD so interactive SPI3 shell sessions on unit #2
     * can't trip a watchdog reset mid-experiment. */
#ifndef GUEST_BUILD
    watchdog_init();
#endif

    vTaskStartScheduler();
#endif /* SDR_GUEST */

    for (;;) {}
}

/* ═══════════════════════════════════════════════════════════════════
 * FreeRTOS Hooks
 * ═══════════════════════════════════════════════════════════════════ */

void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    taskDISABLE_INTERRUPTS();
    fault_display("STACK OVERFLOW", pcTaskName);
    /* Watchdog will reset us */
    for (;;) {}
}

void vApplicationMallocFailedHook(void)
{
    taskDISABLE_INTERRUPTS();
    fault_display("HEAP EXHAUSTED", "pvPortMalloc returned NULL");
    /* Watchdog will reset us */
    for (;;) {}
}

/* ═══════════════════════════════════════════════════════════════════
 * SystemInit override for emulator
 * ═══════════════════════════════════════════════════════════════════ */
#ifdef EMULATOR_BUILD
/* Must match AT32 HAL declaration: "extern unsigned int system_core_clock".
 * The HAL's system_at32f403a_407.c also defines these symbols, but the
 * emu build uses --allow-multiple-definition so main.o's versions win
 * (linked first). */
unsigned int system_core_clock = 240000000;

void SystemInit(void)
{
    /* Stub for the emulator, except for the one thing every build needs: the
     * FPU. The HAL's SystemInit grants CP10/CP11 full access (CPACR bits
     * 20..23); without it the first VFP instruction takes a NOCP usage fault
     * (CFSR 0x00080000), which is how Renode stopped right after the splash. */
    *(volatile uint32_t *)0xE000ED88u |= (0xFu << 20);
    __asm volatile ("dsb\n\tisb" ::: "memory");
}

void system_clock_config(void)
{
    /* Stub — do nothing in emulator mode. */
}
#endif
