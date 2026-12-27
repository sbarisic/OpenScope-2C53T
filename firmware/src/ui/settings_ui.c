/*
 * OpenScope 2C53T - Settings UI
 *
 * Multi-level navigable menu system:
 *   depth 0: Top-level settings (7 items)
 *   depth 1: Oscilloscope settings sub-menu (CH1/CH2/trigger config)
 *   depth 2: About screen (device info)
 */

#include "ui.h"
#include "lcd.h"
#include "font.h"
#include "theme.h"
#include "watchdog.h"
#include "fw_loader.h"
#include "scope_state.h"
#include "scope_layout.h"
#include "math_channel.h"
#include "component_test.h"
#include "shared_mem.h"
#include "auto_off.h"
#include <stdio.h>

/* Top-level menu items */
static const char *settings_items[SETTINGS_ITEM_COUNT] = {
    "Oscilloscope Settings",
    "Sound and Light",
    "Auto Shutdown",
    "Display Mode",
    "Math / Persist",
    "Component Tester",
    "Bode Plot",
    "Startup on Boot",
    "About",
    "FPGA SPI Scanner",
    "Firmware Update",
    "Factory Reset",
#ifdef CH1_STREAM
    "USB Streaming",
#ifdef GUARDED_GUEST
    "Probe Compensation",
#endif
#endif
};

/* Math / Persistence sub-menu items */
#define MATH_SUB_ITEMS  3
static const char *math_sub_labels[MATH_SUB_ITEMS] = {
    "Math Channel",
    "Persistence",
    "Back",
};

/* Layout constants */
#define MENU_TOP        42
#define MENU_ITEM_H     24
#define MENU_LEFT       16
#define MENU_WIDTH      288

/* ═══════════════════════════════════════════════════════════════════
 * Helper: draw a generic menu list
 * ═══════════════════════════════════════════════════════════════════ */

/* Maximum visible items given screen geometry */
#define MENU_VISIBLE    ((LCD_HEIGHT - 20 - MENU_TOP) / MENU_ITEM_H)

static void draw_menu_item(int i, int scroll_offset, int selected_idx,
                           const char *label, const char *value,
                           const theme_t *th)
{
    int row = i - scroll_offset;
    if (row < 0 || row >= MENU_VISIBLE) return;

    uint16_t y = MENU_TOP + row * MENU_ITEM_H;
    bool selected = (i == selected_idx);

    uint16_t bg = selected ? th->menu_selected_bg : th->background;

    if (selected)
        lcd_fill_rect(MENU_LEFT - 4, y, MENU_WIDTH + 8, MENU_ITEM_H - 2, bg);

    if (selected)
        font_draw_string(MENU_LEFT, y + 4, ">",
                         th->highlight, bg, &font_medium);

    uint16_t fg = selected ? th->text_primary : th->text_secondary;
    font_draw_string(MENU_LEFT + 16, y + 4, label, fg, bg, &font_medium);

    if (value)
        font_draw_string_right(MENU_LEFT + MENU_WIDTH - 8, y + 4,
                               value, th->highlight, bg, &font_medium);
}

/* ═══════════════════════════════════════════════════════════════════
 * Top-level settings screen (depth 0)
 * ═══════════════════════════════════════════════════════════════════ */

/* ═══════════════════════════════════════════════════════════════════
 * Math / Persistence sub-menu (depth 3)
 * ═══════════════════════════════════════════════════════════════════ */

/* A page's title. One too long for the large font gets the medium one, in the
 * middle of the same row (a translation can be longer, #160). */
static void draw_page_title(const char *title, const theme_t *th)
{
    const bool fits = font_string_width(title, &font_large) <= LCD_WIDTH - 8;
    const font_t *f = fits ? &font_large : &font_medium;
    font_draw_string_center(LCD_WIDTH / 2, (uint16_t)(20 + (font_large.height - f->height) / 2), title,
                            th->text_primary, th->background, f);
}

static void draw_settings_math(void)
{
    const theme_t *th = theme_get();

    lcd_fill_rect(0, 16, LCD_WIDTH, LCD_HEIGHT - 32, th->background);

    draw_page_title("Math / Persist", th);

    for (int i = 0; i < MATH_SUB_ITEMS; i++) {
        const char *val = NULL;

        if (i == 0) {
            if (math_enabled) {
                val = math_channel_name((math_op_t)math_op);
            } else {
                val = "Off";
            }
        }
        if (i == 1) {
            val = persist_enabled ? "On" : "Off";
        }

        draw_menu_item(i, 0, settings_sub_selected, math_sub_labels[i], val, th);
    }
}

#ifdef DISPLAY_PIPELINE
#include "presenter.h"
static present_view_t menu;
void settings_invalidate(void) { menu.valid=false; }
#endif

static void draw_settings_top(void)
{
    const theme_t *th = theme_get();

    int selected=settings_selected;
    int scroll=selected>=MENU_VISIBLE ? selected-MENU_VISIBLE+1 : 0;
    uint32_t rows=UINT32_MAX;
#ifdef DISPLAY_PIPELINE
    uint32_t key=theme_get_id() | ((uint32_t)startup_mode<<8) |
                 ((uint32_t)auto_off_index()<<16);
    rows=present_rows(&menu,key,scroll,selected);
#endif
    if (rows==UINT32_MAX) {
        lcd_fill_rect(0, 16, LCD_WIDTH, LCD_HEIGHT - 32, th->background);
        draw_page_title("Settings", th);
    }
    for (int i = scroll; i < SETTINGS_ITEM_COUNT && i < scroll+MENU_VISIBLE; i++) {
        if (!(rows & (1u<<i))) continue;
        if (rows!=UINT32_MAX && i!=selected)
            lcd_fill_rect(MENU_LEFT-4, MENU_TOP+(i-scroll)*MENU_ITEM_H,
                          MENU_WIDTH+8, MENU_ITEM_H-2, th->background);
        const char *value = NULL;

        /* Dynamic values for certain items */
#ifdef GUARDED_GUEST
        if (i == 1 || i == 13) value = ">";
#endif
        if (i == 0) value = ">";        /* Has sub-menu */
        if (i == 2) value = auto_off_label();  /* Auto Shutdown */
        if (i == 3) value = th->name;   /* Display Mode: theme name */
        if (i == 4) value = ">";        /* Math/Persist: sub-menu */
        if (i == 5) value = ">";        /* Component Tester */
        if (i == 6) value = ">";        /* Bode Plot */
        if (i == 7) value = startup_mode_name(startup_mode);
        if (i == 8) value = ">";        /* About: has detail screen */
#ifdef GUEST_BUILD
        if (i == 10) value = "USB";
#else
        if (i == 10) value = "DFU";
#endif     /* Firmware Update: reboot to bootloader */

        draw_menu_item(i, scroll, selected, settings_items[i], value, th);
    }
}

/* ═══════════════════════════════════════════════════════════════════
 * Oscilloscope settings sub-menu (depth 1)
 * ═══════════════════════════════════════════════════════════════════ */

static void draw_settings_osc(void)
{
    const theme_t *th = theme_get();
    const scope_state_t *ss = scope_state_get();

    lcd_fill_rect(0, 16, LCD_WIDTH, LCD_HEIGHT - 32, th->background);

    draw_page_title("Oscilloscope", th);

    /* 7 rows fit. Until 2026-12-18 this list did not scroll, and its 8th
     * row (Trigger Edge) could be selected but never seen. */
    int scroll = 0;
    if (settings_sub_selected >= MENU_VISIBLE)
        scroll = settings_sub_selected - MENU_VISIBLE + 1;

    /* CH1 section */
    draw_menu_item(0, scroll, settings_sub_selected,
                   "CH1 Coupling", coupling_labels[ss->ch1.coupling], th);
    draw_menu_item(1, scroll, settings_sub_selected,
                   "CH1 Probe", probe_labels[ss->ch1.probe], th);
    draw_menu_item(2, scroll, settings_sub_selected,
                   "CH1 20M Limit", "n/a", th);   /* no hardware path known (EXP-70) */

    /* CH2 section */
    draw_menu_item(3, scroll, settings_sub_selected,
                   "CH2 Coupling", coupling_labels[ss->ch2.coupling], th);
    draw_menu_item(4, scroll, settings_sub_selected,
                   "CH2 Probe", probe_labels[ss->ch2.probe], th);
    draw_menu_item(5, scroll, settings_sub_selected,
                   "CH2 20M Limit", "n/a", th);   /* no hardware path known (EXP-70) */

    /* Trigger section */
    draw_menu_item(6, scroll, settings_sub_selected,
                   "Trigger Mode", trigger_mode_labels[ss->trigger.mode], th);
    draw_menu_item(7, scroll, settings_sub_selected,
                   "Trigger Edge", trigger_edge_labels[ss->trigger.edge], th);

    draw_menu_item(8, scroll, settings_sub_selected,
                   "Softkeys", scope_bars_mode_name(), th);
#ifdef GUARDED_GUEST
    draw_menu_item(9, scroll, settings_sub_selected, "Vertical scale",
                   ss->true_scale ? "Calibrated" : "Auto-fit", th);
#endif
}

/* ═══════════════════════════════════════════════════════════════════
 * About screen (depth 2)
 * ═══════════════════════════════════════════════════════════════════ */

static void draw_settings_about(void)
{
    const theme_t *th = theme_get();

    lcd_fill_rect(0, 16, LCD_WIDTH, LCD_HEIGHT - 32, th->background);

    draw_page_title("About", th);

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

#ifdef GUEST_BUILD
void draw_settings_screen_update(void)
{

        const theme_t *t=theme_get();
        const char *label[]={"USB ready","Receiving","Verified","Failed"};
        char msg[42];
        lcd_fill_rect(0,16,LCD_WIDTH,LCD_HEIGHT-16,t->background);
        draw_page_title("USB Firmware Update",t);
        snprintf(msg,sizeof msg,"%s  %lu / %lu",label[fw_loader_state()],
                 (unsigned long)fw_loader_bytes(),(unsigned long)fw_loader_expected());
#ifdef GUARDED_GUEST
        if (fw_installing) snprintf(msg,sizeof msg,"Installing, then restart");
#endif
        if (fw_loader_state()==FW_LOADER_ERROR)
            snprintf(msg,sizeof msg,"Failed  code %u",fw_loader_error());
        font_draw_string(14,86,msg,t->highlight,t->background,&font_medium);
        font_draw_string(14,124,"Run cdc_flash.py on PC",t->text_primary,t->background,&font_medium);
        font_draw_string(14,154,"Keep USB connected",t->text_primary,t->background,&font_medium);
}
#endif

#ifdef GUARDED_GUEST
#include "audio_service.h"
#include "settings_store.h"
static void draw_sound(void)
{
    const theme_t *th = theme_get();
    int row = settings_sub_selected;
    int scroll = row >= MENU_VISIBLE ? row - MENU_VISIBLE + 1 : 0;
    lcd_fill_rect(0, 16, LCD_WIDTH, LCD_HEIGHT - 16, th->background);
    draw_page_title("Sound and Light", th);
    char vol[] = "0 / 5";
    vol[0] += instrument_options.volume;
    draw_menu_item(0, scroll, row, "Volume", vol, th);
    for (unsigned i=0; i<FX_COUNT; i++)
        draw_menu_item(i+1, scroll, row, cue_names[i],
            instrument_options.effects & (1u<<i) ? "On" : "Off", th);
    font_draw_string(6,222,"L/R Change   OK Preview   MENU Back",
                     th->text_secondary,th->background,&font_small);
}
#endif

void draw_settings_screen(void)
{
#ifdef DISPLAY_PIPELINE
    if (settings_depth) settings_invalidate();
#endif
    switch (settings_depth) {
#ifdef GUEST_BUILD
    case 7: draw_settings_screen_update(); break;
#endif
#ifdef GUARDED_GUEST
    case 8: draw_sound(); break;
#endif
    case 1:  draw_settings_osc();              break;
    case 2:  draw_settings_about();            break;
    case 3:  draw_settings_math();             break;
    case 4:  draw_component_test_screen();     break;
    case 5:  draw_resistor_calc_screen();      break;
    case 6:  draw_bode_screen();              break;
    default: draw_settings_top();              break;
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
                  COLOR_BLACK);
    font_draw_string(10, y_start - 2, "TASK HEALTH",
                     COLOR_GRAY, COLOR_BLACK, &font_small);

    for (int i = 0; i < count && i < 4; i++) {
        uint16_t y = y_start + 14 + i * 16;
        bool stalled = health_is_stalled(i);
        uint16_t fg = stalled ? COLOR_RED : COLOR_GREEN;

        snprintf(buf, sizeof(buf), "%-8s", tasks[i].name);
        font_draw_string(10, y, buf, fg, COLOR_BLACK, &font_small);

        snprintf(buf, sizeof(buf), "stk:%3lu",
                 (unsigned long)tasks[i].stack_hwm);
        font_draw_string(80, y, buf, COLOR_GRAY, COLOR_BLACK, &font_small);

        font_draw_string(170, y, stalled ? "STALL" : "OK",
                         fg, COLOR_BLACK, &font_small);
    }
}
