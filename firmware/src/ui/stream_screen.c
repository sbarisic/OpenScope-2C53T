#ifdef CH1_STREAM
#include "stream.h"
#include "FreeRTOS.h"
#include "task.h"
#include "ui.h"
#include "fpga.h"
#include "signal_gen.h"
#include "scope_state.h"
#include "presenter.h"
#include "fw_loader.h"
#include "settings_store.h"
#include "meter_autoselect.h"
#include "theme.h"
#include "lcd.h"
#include "font.h"
#include <stdio.h>

bool stream_sw_reset;
static volatile bool pending;
static TickType_t requested;
static uint8_t origin, function;
static bool remote;

bool stream_pending(void) { return pending; }

static bool available(void)
{
#ifdef GUARDED_GUEST
    extern bool probe_active(void);
    if (probe_active()) return false;
#endif
    return !display_snapshot_ok() && !pair_test_active() && fpga.initialized && !fpga.bus_released && !settings_store_pending() &&
           !meter_autoselect_is_running() && !fw_loader_active() && !ui_modal_active && !fpga_holdlog_active() &&
           !siggen_get_config()->output_enabled && !stream_active() &&
           !(current_mode==MODE_SETTINGS && settings_depth);
}

/* A fixed-duration lease cannot be restarted by a poll. Only enable
 * the square wave already selected on the handheld. No profile writes.
 * A local key, loss of CDC or missing pair requests stop the DAC. */
static volatile bool testing;
static volatile TickType_t started, contact;

bool pair_test_active(void) { return testing; }

static bool loopback_ready(void)
{
    const scope_state_t *ss=scope_state_get();
    return stream_usb_online() && !pending && current_mode==MODE_OSCILLOSCOPE &&
           ss && ss->running && ss->ch1.enabled && !ss->ch2.enabled &&
           fpga.channel_mask==1 && ss->timebase_idx<=4 &&
           fpga_acq_rate_idx_get()==ss->timebase_idx &&
           fpga_acq_mode_active()==FPGA_ACQ_PLAIN;
}

bool pair_test_begin(void)
{
    const siggen_config_t *cfg=siggen_get_config();
    vTaskSuspendAll();
    bool ok=available() && loopback_ready() && cfg->waveform==SIGGEN_SQUARE &&
            cfg->frequency_hz>=1000 && cfg->frequency_hz<=25000;
    if (ok) {
        started=contact=xTaskGetTickCount();
        testing=true;
        siggen_enable(true);
    }
    xTaskResumeAll();
    return ok;
}

void pair_test_contact(void)
{
    if (testing) contact=xTaskGetTickCount();
}

void pair_test_service(bool cancel)
{
    if (!testing) return;
    vTaskSuspendAll();
    TickType_t now=xTaskGetTickCount();
    if (testing && (cancel || !loopback_ready() || ui_modal_active ||
        now-started>=pdMS_TO_TICKS(5000) || now-contact>=pdMS_TO_TICKS(700))) {
        siggen_enable(false);
        testing=false;
    }
    xTaskResumeAll();
}

bool stream_route(const uint8_t *p, unsigned n, uint8_t state[3])
{
    taskENTER_CRITICAL();
    state[0]=current_mode;
    state[1]=meter_submode;
    bool valid=!n || (n==3 && !pending && available() &&
        (!p || (p[0]==state[0] && p[1]==state[1] && p[2]==4)));
    if (valid && n) {
        origin=state[0];
        function=state[1];
        remote=p!=NULL;
        requested=xTaskGetTickCount();
        pending=true;
    }
    state[2]=pending;
    taskEXIT_CRITICAL();
    return valid;
}

/* Called by the SPI3 owner only, after the last complete transaction.
 * Leave time for the CDC response and status paint before resetting. */
bool stream_transition_due(void)
{
    if (!pending) return false;
    TickType_t elapsed=xTaskGetTickCount()-requested;
    if (elapsed<pdMS_TO_TICKS(350)) return false;
    if (elapsed>pdMS_TO_TICKS(2000) || !available() || current_mode!=origin ||
        meter_submode!=function || (remote && !stream_usb_online())) {
        pending=false;
        return false;
    }
    return true;
}

void stream_screen(void)
{
    const theme_t *t=theme_get();
    static unsigned old=255;
    stream_view_t v=stream_view();
    unsigned m=pending ? STR_LOADING : v.mode;
    if (old!=m) {
        old=m;
        lcd_clear(COLOR_BLACK);
        font_draw_string_center(160,34,"USB Streaming",t->highlight,COLOR_BLACK,&font_large);
        const char *state=m==STR_LOADING ? "Switching..." : m==STR_LIVE ? "CH1 live" :
            m==STR_WAIT ? "Waiting for PC" : m==STR_RESTORING ? "Returning..." :
            m==STR_IMAGE_ERROR ? "FPGA check failed" : "Stream stopped";
        font_draw_string_center(160,92,state,t->text_primary,COLOR_BLACK,&font_medium);
        if (!pending)
            font_draw_string_center(160,204,"OK   Return to Settings",t->highlight,COLOR_BLACK,&font_medium);
    }
    if (m==STR_LIVE && v.divisor) {
        char line[48];
        snprintf(line,sizeof line,"%lu S/s   Drops %lu  ",(unsigned long)(STREAM_CLOCK/v.divisor),
                 (unsigned long)v.drops);
        font_draw_string(14,142,line,t->text_primary,COLOR_BLACK,&font_medium);
    }
}
#endif
