/* Battery Diagnostics is Toolset row 2. Higher subindices belong to the
 * full-reference dialog, shared with the Settings shortcut. */
#pragma once
#include "ui.h"
#include "battery.h"
#include "font.h"
#include "theme.h"
#include "lcd.h"
#include <stdio.h>

enum { BM_DIAG=2, BM_CANCEL, BM_SET, BM_CLEAR, BM_SAVED, BM_FAILED, BM_INVALID };

static unsigned battery_mark_key(unsigned choice, button_id_t key)
{
    if (key==BTN_MENU) return BM_DIAG;
    if (choice>=BM_SAVED) return key==BTN_OK ? BM_DIAG : choice;
    if (key==BTN_UP || key==BTN_LEFT) return choice==BM_CANCEL ? BM_CLEAR : choice-1;
    if (key==BTN_DOWN || key==BTN_RIGHT) return choice==BM_CLEAR ? BM_CANCEL : choice+1;
    if (key!=BTN_OK) return choice;
    if (choice==BM_CANCEL) return BM_DIAG;
    uint16_t mv=battery_read_mv();
    if (choice==BM_SET && !battery_full_valid(mv)) return BM_INVALID;
    return battery_save_full(choice==BM_CLEAR ? 0 : mv) ? BM_SAVED : BM_FAILED;
}

static void battery_mark_draw(unsigned choice, unsigned previous, bool fresh)
{
    static unsigned last_mv;
    unsigned mv=battery_read_mv();
    fresh |= previous==BM_DIAG || (choice>=BM_SAVED && previous!=choice);
    if (!fresh && choice==previous && (choice>=BM_SAVED || last_mv==mv)) return;
    last_mv=mv;
    const theme_t *t=theme_get();
    unsigned bg=t->background;
    char line[48];
    lcd_protect(0,0,0,0);
    if (fresh) {
        lcd_fill_rect(0,18,320,222,bg);
        font_draw_string_center(160,28,"Battery gauge",t->highlight,bg,&font_medium);
        unsigned full=battery_full_mv;
        if (full) snprintf(line,sizeof line,"Full charge   %u.%03u V",full/1000,full%1000);
        else snprintf(line,sizeof line,"Full charge   Default");
        font_draw_string_center(160,52,line,t->text_primary,bg,&font_medium);
        if (choice>=BM_SAVED) {
            const char *msg=choice==BM_INVALID ? "Need 3.740 to 4.500 V" :
                            choice==BM_FAILED ? "Save failed" : full ? "Full voltage saved" : "Default restored";
            font_draw_string_center(160,115,msg,choice==BM_SAVED?t->success:t->warning,bg,&font_medium);
        }
        font_draw_string_center(160,216,choice>=BM_SAVED?"OK  Back":"Arrows  Choose    OK  Confirm    MENU  Back",
                                t->text_primary,bg,&font_small);
    }
    if (choice<BM_SAVED) {
        static const char *const labels[]={"Cancel","Set current voltage to 100%","Use default scale"};
        for (unsigned i=0;i<3;i++) {
            bool selected=choice==BM_CANCEL+i;
            if (!fresh && (choice==previous || (!selected && previous!=BM_CANCEL+i))) continue;
            unsigned fill=selected?t->highlight:t->status_bar_bg, y=102+i*33;
            lcd_fill_rect(20,y,280,8,fill);
            font_draw_string_box(20,y+8,280,labels[i],selected?bg:t->text_primary,fill,
                                 &font_medium,FONT_ALIGN_CENTER);
            lcd_fill_rect(20,y+24,280,5,fill);
        }
        if (mv) snprintf(line,sizeof line,"Live reading   %u.%03u V",mv/1000,mv%1000);
        else snprintf(line,sizeof line,"Waiting for reading");
        font_draw_string_box(20,74,280,line,battery_full_valid(mv)?t->text_primary:t->warning,
                             bg,&font_medium,FONT_ALIGN_CENTER);
    }
    lcd_protect(0,18,320,222);
}
