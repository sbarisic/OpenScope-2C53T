/* OpenScope Settings and instrument utilities. */
#include "ui.h"
#include "audio_ui.h"
#include "presenter.h"
#include "stream.h"
#include "lcd.h"
#include "font.h"
#include "theme.h"
#include "watchdog.h"
#include "scope_state.h"
#include "scope_layout.h"
#include "math_channel.h"
#include "component_test.h"
#include "shared_mem.h"
#include "auto_off.h"
#include <stdio.h>

#include "settings_options.h"

#define MENU_LEFT 16
static void draw_settings_about(void)
{
    const theme_t *th = theme_get();

    lcd_fill_rect(0, 16, LCD_WIDTH, LCD_HEIGHT - 32, th->background);

    font_draw_string_center(LCD_WIDTH / 2, 20, "About",
                            th->text_primary, th->background, &font_large);

    uint16_t y = 55;
    uint16_t fg = th->text_secondary;
    uint16_t bg = th->background;

    font_draw_string(MENU_LEFT, y, "OpenScope 2C53T", th->text_primary, bg, &font_medium);
    y += 22;
    /* The image's build stamp, the same one `version` prints over USB, so a
     * tester can say which image a report is about without a shell. This
     * line said "Custom Firmware v0.2" through v0.5.0 (2026-12-16). */
    font_draw_string(MENU_LEFT, y, "Build " __DATE__ " " __TIME__, fg, bg, &font_medium);
    y += 22;
    font_draw_string(MENU_LEFT, y, "MCU: AT32F403A @240MHz", fg, bg, &font_medium);
    y += 22;
    font_draw_string(MENU_LEFT, y, "LCD: ST7789V 320x240", fg, bg, &font_medium);
    y += 22;
    font_draw_string(MENU_LEFT, y, "RTOS: FreeRTOS", fg, bg, &font_medium);
    y += 26;

    /* Pool status */
    {
        char pbuf[40];
        snprintf(pbuf, sizeof(pbuf), "Pool: %s (%luKB)",
                 shared_mem_owner_name(),
                 (unsigned long)(shared_mem_owner_need() / 1024));
        font_draw_string(MENU_LEFT, y, pbuf, th->highlight, bg, &font_small);
        y += 14;
        snprintf(pbuf, sizeof(pbuf), "Heap free: %luB  Transitions: %lu",
                 (unsigned long)xPortGetFreeHeapSize(),
                 (unsigned long)shared_mem_transition_count());
        font_draw_string(MENU_LEFT, y, pbuf, fg, bg, &font_small);
    }
    y += 20;

    font_draw_string(MENU_LEFT, y, "License: GPL v3",
                     th->text_secondary, bg, &font_small);

    y += 24;
    font_draw_string_center(LCD_WIDTH / 2, y, "MENU to go back",
                            th->text_secondary, bg, &font_small);
}

/* ═══════════════════════════════════════════════════════════════════
 * Public entry point — dispatches by depth
 * ═══════════════════════════════════════════════════════════════════ */

void draw_settings_screen(void)
{
#ifdef DISPLAY_PIPELINE
    if (stream_active()) paint.title=NULL;
    else stream_valid=false;
#endif
#ifdef CH1_STREAM
    if (stream_active()) {
        const theme_t *th=theme_get();
        stream_view_t v=stream_view();
        char line[48];
#ifdef DISPLAY_PIPELINE
        static stream_view_t prev;
        static uint32_t last;
        uint32_t now=xTaskGetTickCount();
        bool fresh=!stream_valid || now-last>500 || v.mode!=prev.mode || v.divisor!=prev.divisor || stream_exit_delayed();
        stream_valid=true;
        last=now;
        if (!fresh && v.source==prev.source && v.range==prev.range &&
            v.ac==prev.ac && v.drops==prev.drops && v.faults==prev.faults) return;
        if (!fresh && (v.source!=prev.source || v.range!=prev.range || v.ac!=prev.ac))
            lcd_fill_rect(0,95,LCD_WIDTH,font_small.height,th->background);
        prev=v;
        if (fresh)
#endif
            lcd_fill_rect(0,16,LCD_WIDTH,LCD_HEIGHT-16,th->background);
        font_draw_string_center(160,28,"USB STREAMING",th->text_primary,th->background,&font_large);
        const char *status=v.mode==STR_LOADING?"Loading streaming FPGA":
            v.mode==STR_RESTORING?"Restoring instrument FPGA":
            v.mode==STR_IMAGE_ERROR?"FPGA switch failed - OK to exit":
            stream_exit_delayed()?"Still stopping - waiting for FPGA":v.mode==STR_LIVE?"Connected":v.mode==STR_ERROR?"Stream error":"Waiting for PC";
        font_draw_string_center(160,65,status,th->highlight,th->background,&font_small);
        if (v.mode==STR_LIVE) {
            unsigned rate=(v.source==3?15000000u:STREAM_CLOCK)/v.divisor;
            if (v.source)
                snprintf(line,sizeof line,"%s TEST    %u S/s",v.source==6?"LAG":v.source==5?"TRI":v.source==4?"FPGA RUNS":v.source==1?"FPGA":"MCU",rate);
            else
                snprintf(line,sizeof line,"CH1 %u S/s  Range %u  %s",rate,v.range,v.ac?"AC":"DC");
            font_draw_string_center(160,95,line,th->text_primary,th->background,&font_small);
        }
#ifdef DISPLAY_PIPELINE
        lcd_fill_rect(0,130,LCD_WIDTH,font_small.height,th->background);
#endif
        snprintf(line,sizeof line,"Lost samples %lu   Faults %lu",(unsigned long)v.drops,(unsigned long)v.faults);
        font_draw_string_center(160,130,line,th->text_primary,th->background,&font_small);
        font_draw_string_center(160,190,"[ OK ]  Stop and select mode",th->text_primary,th->background,&font_small);
        return;
    }
#endif
#ifdef RS3_SCOPE
    if(sys_panel.open) {system_draw();return;}
#endif
    unsigned d=settings_depth;
    const page_t *page=page_at(d);
    if (page) {draw_page(page,d);return;}
    paint.title=NULL;
    lcd_fill_rect(0,210,320,30,theme_get()->background);
    switch (d) {
    case 2:  draw_settings_about();            break;
    case 4:  draw_component_test_screen();     break;
    case 5:  draw_resistor_calc_screen();      break;
    case 6:  draw_bode_screen();              break;
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Task health diagnostics panel
 * ═══════════════════════════════════════════════════════════════════ */

void draw_health_panel(uint16_t y_start)
{
    const task_health_t *tasks = health_get_tasks();
    int count = health_get_count();
    char buf[40];

    lcd_fill_rect(0, y_start - 4, LCD_WIDTH, LCD_HEIGHT - y_start + 4,
                  theme_get()->background);
    font_draw_string(10, y_start - 2, "TASK HEALTH",
                     theme_get()->text_secondary, theme_get()->background, &font_small);

    for (int i = 0; i < count && i < 4; i++) {
        uint16_t y = y_start + 14 + i * 16;
        bool stalled = health_is_stalled(i);
        uint16_t fg = stalled ? theme_get()->warning : theme_get()->success;

        snprintf(buf, sizeof(buf), "%-8s", tasks[i].name);
        font_draw_string(10, y, buf, fg, theme_get()->background, &font_small);

        snprintf(buf, sizeof(buf), "stk:%3lu",
                 (unsigned long)tasks[i].stack_hwm);
        font_draw_string(80, y, buf, theme_get()->text_secondary, theme_get()->background, &font_small);

        font_draw_string(170, y, stalled ? "STALL" : "OK",
                         fg, theme_get()->background, &font_small);
    }
}
