/* Display task owns all simulation, LCD and shared workspace access.
 * Input publishes a few timestamped presses. MENU cannot be queued behind
 * a game action, and a held launch OK never pauses a game. */
#include "settings_apps.h"
#include "pulse_flight.h"
#include "utah_teapot.h"
#include "lcd.h"
#include "font.h"
#include "presenter.h"
#include "shared_mem.h"
#include "persistence.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#ifdef FEATURE_FFT
#include "fft.h"
#endif

typedef struct {
    union { teapot_t pot; flight_t flight; };
    uint16_t row[320];
} workspace_t;
_Static_assert(sizeof(workspace_t) <= APP_RAM, "Settings workspace too large");
static workspace_t *work;
static struct { uint32_t when; uint8_t key; } events[8];
static volatile uint8_t head, tail;
static volatile bool closing;
static bool restore_fft, restore_persist;
static persist_mode_t persist_mode;
static unsigned best;
static uint32_t start, last, frames, interval;

bool settings_app_active(void)
{
    return current_mode == MODE_SETTINGS &&
           (settings_depth == DEPTH_FLIGHT || settings_depth == DEPTH_TEAPOT);
}

void settings_app_open(int depth)
{
    if (closing) return;
    head = tail = 0;
    settings_depth = depth;
}

void settings_app_key(button_id_t key)
{
    if (key == BTN_MENU) {
        closing = true;
        settings_depth = 0;
    } else if (settings_depth == DEPTH_FLIGHT && (key == BTN_UP || key == BTN_OK)) {
        uint8_t next = (head + 1) % 8;
        if (next == tail) return;
        events[head].key = key;
        events[head].when = xTaskGetTickCount();
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        head = next;
    }
}

bool settings_app_close_if_needed(void)
{
    if (!work && !closing) return false;
#ifdef DISPLAY_PIPELINE
    lcd_dma_drain();
    settings_display_invalidate();
    display_invalidate();
#endif
    if (work) {
        shared_mem_release_app();
        work = NULL;
#ifdef FEATURE_FFT
        if (restore_fft) {
            fft_config_t cfg = *fft_get_config();
            fft_init(&cfg);
#ifdef DISPLAY_PIPELINE
            spectrum_invalidate();
#endif
        }
#endif
        if (restore_persist) {
            persist_init();
            persist_set_mode(persist_mode);
        }
    }
    if (settings_depth == DEPTH_FLIGHT || settings_depth == DEPTH_TEAPOT)
        settings_depth = 0;
    closing = false;
    return true;
}

#include "theme.h"
static void label(int y, const char *text, uint16_t color)
{
    lcd_fill_rect(0, y, 320, 24, theme_get()->status_bar_bg);
    font_draw_string_center(160, y+5, text, color, theme_get()->status_bar_bg, &font_small);
}

static bool begin(uint32_t now)
{
    restore_fft = restore_persist = false;
#ifdef DISPLAY_PIPELINE
    display_history_reset();
    settings_display_invalidate();
#endif
#ifdef FEATURE_FFT
    if (shared_mem_owner() == SHMEM_OWNER_FFT && fft_is_initialized()) {
        restore_fft = true;
        fft_deinit();
    }
#endif
    if (persist_is_initialized()) {
        restore_persist = true;
        persist_mode = persist_get_mode();
        persist_deinit();
    }
    work = (workspace_t *)shared_mem_acquire(SHMEM_OWNER_APP);
    if (!work) {
        closing = true;
        settings_depth = 0;
        scope_show_popup("Workspace busy");
        return false;
    }
    ui_popup_overlay_cancel();
    start = interval = last = now;
    frames = 0;
    if (settings_depth == DEPTH_FLIGHT) flight_init(&work->flight, now);
    return true;
}

void settings_app_draw(uint32_t now, bool repaint)
{
    bool first = !work;
    bool game = settings_depth == DEPTH_FLIGHT;
    if (first && !begin(now)) return;
    first |= repaint;
    char text[64];
    if (game) {
        flight_t *f = &work->flight;
        unsigned old_score = f->score;
        enum flight_status old = f->state;
        while (tail != head) {
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
            uint32_t t = events[tail].when;
            if ((int32_t)(t-now) > 0) break;
            if ((int32_t)(t-last) > 0) {
                flight_advance(f, t-last);
                last = t;
            }
            flight_key(f, events[tail].key);
            tail = (tail+1)%8;
        }
        flight_advance(f, now-last);
        last = now;
        if (!first && old == f->state && old != FLYING) return;
        if (best < f->score) best = f->score;
        if (first || old_score != f->score) {
            snprintf(text, sizeof text, "PULSE FLIGHT     %03u      BEST  %03u", f->score, best);
            label(0, text, theme_get()->highlight);
        }
        if (first || old != f->state) {
            static const char *const cues[] = {
                "UP  Launch      MENU  Exit", "UP  Boost     OK  Pause     MENU  Exit",
                "PAUSED     OK  Resume     MENU  Exit", "SIGNAL LOST     UP  Retry     MENU  Exit"
            };
            label(216, cues[f->state], f->state == CRASH ? theme_get()->warning : theme_get()->text_primary);
        }
    } else {
        if (first) {
            label(0, "UTAH TEAPOT", theme_get()->highlight);
            label(216, "Wireframe      MENU  Exit", theme_get()->text_primary);
        }
        if (now-interval >= 1000) {
            snprintf(text, sizeof text, "UTAH TEAPOT      %lu FPS",
                     (unsigned long)((frames*1000 + (now-interval)/2)/(now-interval)));
            label(0, text, theme_get()->highlight);
            interval = now;
            frames = 0;
        }
        teapot_project(&work->pot, now-start);
    }
    for (unsigned y = 0; y < 192; y++) {
        if (game) flight_row(&work->flight, y, work->row);
        else teapot_row(&work->pot, y, work->row);
        /* lcd_submit copies this row to one of two DMA strips. */
        lcd_blit_rect(0, 24+y, 320, 1, work->row);
    }
#ifdef DISPLAY_PIPELINE
    lcd_dma_drain();
#endif
    ++frames;
}
