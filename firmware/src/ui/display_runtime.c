#ifdef DISPLAY_PIPELINE
#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "task.h"
#include "lcd.h"
#include "presenter.h"
#include "ui.h"
#include <string.h>

present_clock_t display_clock;
volatile present_stats_t display_stats;
volatile uint8_t display_quality, display_trace;
volatile bool display_half,display_detail;
volatile bool display_timer_only, display_no_dma, display_pattern, display_reverse, display_force_dma;
volatile bool display_repaint, display_request_reset;
volatile uint32_t display_input_tick;
static uint32_t start_px,start_win,probe_at,probe_until,source;
static bool probing,active;
static volatile bool painting, snapshot;
static volatile TickType_t snapshot_at;

/* The shell is the sole reader. Freeze presentation between complete
 * paints only. Acquisition and the keyboard remain scheduled. */
bool display_snapshot_ok(void)
{
    return snapshot && !ui_modal_active &&
           xTaskGetTickCount()-snapshot_at < pdMS_TO_TICKS(3500);
}
bool display_snapshot_begin(void)
{
    if (ui_modal_active || !display_clock.initialized) return false;
    snapshot_at=xTaskGetTickCount();
    snapshot=true;
    while (painting && display_snapshot_ok()) vTaskDelay(1);
    if (!painting && display_snapshot_ok()) return true;
    snapshot=false;
    return false;
}
void display_snapshot_end(void) { snapshot=false; }

void display_scope_source(uint32_t id) { source=id; }

/* Transfer LCD ownership to the input task only after the current view
 * has retired its final strip. The display task drains commands while
 * the overlay is visible. No interrupt mask across a draw or bus wait. */
void display_takeover(void)
{
    snapshot=false;
    ui_modal_active=true;
    while (painting) vTaskDelay(1);
    display_repaint=true;
}

static void fallback(uint32_t now,uint8_t reason)
{
    if (display_clock.locked) ++display_stats.lost_sync;
    if (reason) ++display_stats.scan_fails;
    display_stats.fail_reason=reason;
    probing=false;
    probe_at=xTaskGetTickCount()+3000;
    present_init(&display_clock,now);
}

/* Read only between complete frames. This instrument's TE wiring isn't
 * assumed. During calibration wake at 1 ms for line samples, never hold
 * the CPU in a loop waiting for VSYNC. */
uint32_t display_wait(void)
{
    present_clock_t *c=&display_clock;
    uint32_t now=DWT->CYCCNT;
    if (!c->initialized) {
        present_init(c,now);
        probe_at=xTaskGetTickCount()+50;
    }
    if (ui_modal_active || display_snapshot_ok()) return 16;
    int32_t left=(int32_t)(c->next-now);
    if (left<=0) return 0;
    if (probing && !c->locked) return 1;
    /* Occasionally take a second phase sample to detect a stalled line
     * even if all the regular samples coincide with the same scanline. */
    if (c->locked && left>480000) return (left-240000)/240000;
    return ((uint32_t)left+239999u)/240000u;
}

bool display_due(void)
{
    present_clock_t *c=&display_clock;
    if (ui_modal_active || display_snapshot_ok()) return false;
    painting=true;
    if (ui_modal_active || display_snapshot_ok()) { painting=false; return false; }
    uint32_t now=DWT->CYCCNT;
    uint32_t tick=xTaskGetTickCount();
    if (display_request_reset) {
        display_request_reset=false;
        taskENTER_CRITICAL();
        memset((void *)&display_stats,0,sizeof display_stats);
        taskEXIT_CRITICAL();
    }
    if (display_timer_only) {
        if (probing || c->locked) fallback(now,0);
    } else {
        if (!probing && (int32_t)(tick-probe_at)>=0) {
            /* ST7789V RDDMADCTL / RDDCOLMOD follow the actual 36h / 3Ah
             * initialization. Disconnected read buses often return 00/FF. */
            display_stats.madctl=lcd_read_register(0x0b,1);
            display_stats.colmod=lcd_read_register(0x0c,1);
            if ((display_stats.madctl&0xfcu)==0xa0 &&
                (display_stats.colmod&7u)==5u) {
                probing=true;
                probe_until=tick+750;
            } else fallback(now,1);
        }
        if (probing) {
            uint32_t before=DWT->CYCCNT;
            unsigned line=lcd_read_register(0x45,2);
            now=DWT->CYCCNT;
            display_stats.raw_scan=line;
            /* USB or acquisition can preempt this two-byte read. A
             * delayed timestamp is not evidence that the panel jumped. */
            bool delayed=now-before>60000u;
            if (!present_observe(c,before+(now-before)/2,(uint16_t)line,delayed))
                fallback(now,2);
            else if (!c->locked && (int32_t)(tick-probe_until)>=0) fallback(now,3);
            else if (delayed || c->suspect) ++display_stats.scan_ignored;
        }
    }
    uint32_t skips;
    if (display_half && c->divisor<2) c->divisor=2;
    active=present_step(c,now,&skips);
    display_stats.skipped+=skips;
    if (active) ++display_stats.slots;
    start_px=lcd_stat_px;
    start_win=lcd_stat_win;
    source=0;
    c->start=now;
    lcd_dma_enable(!display_no_dma);
    return active;
}

void display_tick_end(void)
{
    if (!painting) return;
    lcd_dma_enable(0);
    uint32_t pixels=lcd_stat_px-start_px;
    if (pixels) {
        uint32_t cost=DWT->CYCCNT-display_clock.start;
        display_stats.pixels+=pixels;
        display_stats.windows+=lcd_stat_win-start_win;
        ++display_stats.frames;
        ++display_stats.hist[present_bucket(cost)];
        display_stats.frame_cycles=cost;
        if (cost>display_stats.worst) display_stats.worst=cost;
        if (active && (int32_t)(DWT->CYCCNT-display_clock.next)>0) ++display_stats.late;
        else if (active) ++display_stats.complete;
        if (active) present_feedback(&display_clock,cost,display_quality);
        if (source && source!=display_stats.last_source) {
            display_stats.last_source=source;
            ++display_stats.presented;
        }
        if (display_input_tick) {
            uint32_t elapsed=xTaskGetTickCount()-display_input_tick;
            if (elapsed>display_stats.input_max) display_stats.input_max=elapsed;
            display_input_tick=0;
        }
        if ((display_stats.frames&63u)==1)
            display_stats.stack_words=uxTaskGetStackHighWaterMark(NULL);
    } else if (active) ++display_stats.idle;
    painting=false;
}
#endif
