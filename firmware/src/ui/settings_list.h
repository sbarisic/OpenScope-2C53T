/* Shared Settings list and modal value menu. Only the input owner applies
 * a choice. The renderer never calls setters or touches flash. */
#pragma once
#include <stdio.h>
#include "softkey.h"
#include "font.h"
#include "theme.h"

typedef struct {
    const char *label, *value;
    const char *const *choices;
    uint8_t count, current;
} setting_row_t;
typedef setting_row_t (*setting_fn)(unsigned row);

#define SET_OPTIONS(label,values,index) \
    ((setting_row_t){label,NULL,values,sizeof(values)/sizeof(*(values)),index})
#define SET_LINK(label,value) ((setting_row_t){label,value,NULL,0,0})

enum { SET_ROWS=7, SET_H=22, SET_Y=43, SET_NO_SAVE=255 };
enum { SAVE_NONE, SAVE_OK, SAVE_ERROR };
typedef struct {
    const char *title;
    uint8_t theme,first,row,choice,top,notice;
} settings_paint_t;

/* A nonzero choice is a one-based cursor. MENU dismisses without applying.
 * Return the zero-based value on OK, -1 otherwise. */
static inline int settings_pick(volatile uint8_t *choice,unsigned n,button_id_t key)
{
    if (!n || !*choice || *choice>n || key==BTN_MENU) {*choice=0;return -1;}
    unsigned i=*choice-1;
    if (key==BTN_OK) {*choice=0;return i;}
    if (key==BTN_UP || key==BTN_LEFT) *choice=i?i:n;
    if (key==BTN_DOWN || key==BTN_RIGHT) *choice=i+1<n?i+2:1;
    return -1;
}

static inline unsigned settings_first(unsigned row,unsigned n,unsigned limit)
{
    unsigned first=row>limit/2 ? row-limit/2:0;
    return first+limit<=n ? first:n>limit?n-limit:0;
}

static void settings_list(settings_paint_t *old,const char *title,setting_fn get,
                          unsigned count,unsigned row,unsigned save,
                          unsigned choice,unsigned notice)
{
    if (row>=count) return;
    const theme_t *t=theme_get();
    setting_row_t item=get(row);
    if (choice>item.count) choice=0;
    unsigned first=settings_first(row,count,SET_ROWS);
    unsigned top=choice?settings_first(choice-1,item.count,SET_ROWS):0;
    bool fresh=old->title!=title || old->theme!=theme_get_id() || old->first!=first ||
               (old->choice && (!choice || old->row!=row));
    bool popup=fresh || !old->choice || old->top!=top;
    if (fresh) {
        lcd_fill_rect(0,17,320,193,t->background);
        font_draw_string(7,22,title,t->text_primary,t->background,&font_medium);
    }
    if (fresh || row!=old->row || choice!=old->choice) {
        char number[24];
        snprintf(number,sizeof number,"%u / %u",choice?choice:row+1,choice?item.count:count);
        font_draw_string_box(231,23,82,number,t->highlight,t->background,&font_small,FONT_ALIGN_RIGHT);
    }
    if (fresh || (choice && !old->choice)) {
        lcd_fill_rect(0,210,320,30,t->status_bar_bg);
        font_draw_string_center(160,219,choice?"MENU  Cancel     Arrows  Move     OK  Apply":
            "MENU  Back     Up / Down     OK  Select",t->text_primary,t->status_bar_bg,&font_small);
    }
    if (fresh || (!choice && (old->row!=row || old->notice!=notice))) {
        for (unsigned i=first;i<count && i<first+SET_ROWS;i++) {
            if (!fresh && i!=row && i!=old->row && i!=save) continue;
            unsigned y=SET_Y+(i-first)*SET_H;
            if (first<=save && i>save) {
                if (i==save+1) lcd_fill_rect(7,y+3,306,1,t->grid_center);
                y+=7;
            }
            bool active=i==row;
            uint16_t bg=active?t->highlight:t->status_bar_bg;
            uint16_t fg=active?t->background:t->text_primary;
            setting_row_t r=get(i);
            const char *v=r.count && r.current<r.count ? r.choices[r.current]:r.value;
            if (i==save) v=notice==SAVE_OK?"Saved":notice==SAVE_ERROR?"Save failed":"";
            unsigned right=v && *v ? font_string_width(v,&font_medium)+9:0;
            if (right>146) right=146;
            lcd_fill_rect(6,y,308,3,bg);
            lcd_fill_rect(6,y+3,8,16,bg);
            font_draw_string_box(14,y+3,292-right,r.label,fg,bg,&font_medium,FONT_ALIGN_LEFT);
            if (right) font_draw_string_box(306-right,y+3,right,v,
                active?fg:i==save && notice==SAVE_ERROR?t->warning:t->highlight,bg,&font_medium,FONT_ALIGN_RIGHT);
            lcd_fill_rect(306,y+3,8,16,bg);
            lcd_fill_rect(6,y+19,308,1,bg);
        }
    }
    if (choice && (popup || choice!=old->choice)) {
        unsigned shown=item.count>SET_ROWS?SET_ROWS:item.count;
        unsigned h=shown*SET_H+4,y=SET_Y+(row-first)*SET_H;
        if (y+h>207) y=207-h;
        if (popup) lcd_fill_rect(160,y,154,h,t->grid_center);
        for (unsigned i=top;i<top+shown;i++) {
            if (!popup && i+1!=choice && i+1!=old->choice) continue;
            unsigned py=y+2+(i-top)*SET_H;
            bool focus=i+1==choice;
            uint16_t bg=focus?t->highlight:t->background;
            uint16_t fg=focus?t->background:t->text_primary;
            lcd_fill_rect(162,py,150,SET_H,bg);
            if (i==item.current) lcd_fill_rect(167,py+8,5,5,focus?fg:t->success);
            font_draw_string_box(178,py+4,130,item.choices[i],fg,bg,&font_medium,FONT_ALIGN_LEFT);
        }
    }
    *old=(settings_paint_t){title,theme_get_id(),first,row,choice,top,notice};
}
