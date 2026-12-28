#pragma once
#include "instrument_menu.h"
#include "picker_tile.h"
#include "app_icons.h"

#ifdef AWG
#define MODE_TILE_COUNT 8
#elif defined(PAIRED_APPS)
#define MODE_TILE_COUNT 7
#else
#define MODE_TILE_COUNT 6
#endif

#define MODE_LABELS {"Oscilloscope","Multimeter","Signal Generator","CAN Monitor","USB Streaming","Settings","SDR","Toolset"}
static const uint16_t *const mode_icons[] = {
    [DEST_SCOPE] = icon_scope, [DEST_METER] = icon_meter,
    [DEST_GENERATOR] = icon_generator, [DEST_CAN] = icon_can,
    [DEST_STREAM] = icon_usb, [DEST_SETTINGS] = icon_settings,
    [DEST_SDR] = icon_radio, [DEST_TOOLSET] = icon_tools
};

static bool mode_right_tile(unsigned i) { return i>=3 && i<DEST_TOOLSET; }
static unsigned mode_tile_row(unsigned i) { return mode_right_tile(i)?i-3:i==DEST_TOOLSET?3:i; }
static unsigned mode_column_height(unsigned right) { return right ? (MODE_TILE_COUNT==6?3:4) : (MODE_TILE_COUNT==8?4:3); }

static void mode_header(int i, const char *const *labels, const theme_t *t)
{
    lcd_fill_rect(0,18,320,222,t->background);
    font_draw_string(7,21,"Select mode",t->text_primary,t->background,&font_medium);
    font_draw_string_right(313,23,i<0?"Choose next":labels[i],
                           t->highlight,t->background,&font_small);
    lcd_fill_rect(0,210,320,30,t->status_bar_bg);
    font_draw_string_center(160,218,i<0?"Arrows  Navigate      OK  Select":
        "MENU  Back     Arrows  Navigate     OK  Select",t->text_primary,t->status_bar_bg,&font_small);
}

#define TOOL_LABELS {"CH1 Probe","CH2 Probe","Battery Diagnostics"}
static void tool_header(unsigned item,bool fresh,const theme_t *t)
{
    if (fresh) {
        lcd_fill_rect(0,18,320,222,t->background);
        font_draw_string(8,25,"Toolset",t->highlight,t->background,&font_medium);
        lcd_fill_rect(0,210,320,30,t->status_bar_bg);
        font_draw_string_center(160,218,"MENU  Back     Up / Down     OK  Open",t->text_primary,t->status_bar_bg,&font_small);
    }
    font_draw_string_box(0,183,320,item==2?"Voltage history and charger status":"10x probe compensation  /  Built-in GEN",
                         t->text_secondary,t->background,&font_small,FONT_ALIGN_CENTER);
}

static void tool_tile(unsigned i,const char *label,bool selected,const theme_t *t)
{
    draw_picker_tile(8,48+44*i,304,38,label,i==2?icon_battery:icon_probe,selected,false,t);
}

static void mode_tile(unsigned i, const char *label, bool selected, bool disabled, const theme_t *t)
{
    unsigned x=mode_right_tile(i)?164:6, h=mode_column_height(mode_right_tile(i))==4?41:55;
    unsigned y=44+mode_tile_row(i)*h;
    draw_picker_tile(x,y,150,h-3,label,mode_icons[i],selected,disabled,t);
}
