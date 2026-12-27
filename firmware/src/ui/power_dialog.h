#pragma once
#include "font.h"
#include "lcd.h"
#include "theme.h"

/* The display task owns the LCD. Only repaint a changing button pair or
 * the progress line, even with live acquisition behind the dialog. */
static inline void power_dialog_draw(unsigned view,unsigned last)
{
    const theme_t *t=theme_get();
    uint16_t bg=t->status_bar_bg, accent=t->highlight;
    if (!last) {
        lcd_fill_rect(32,59,256,122,accent);
        lcd_fill_rect(34,61,252,118,bg);
        font_draw_string_center(160,71,"Power off?",t->text_primary,bg,&font_medium);
        font_draw_string_center(160,97,"Hold POWER for 4 s",t->text_secondary,bg,&font_small);
    }
    if (!last || (last==2)!=(view==2)) {
        for (unsigned i=0;i<2;++i) {
            bool selected=i==(view==2);
            unsigned x=48+116*i, fill=selected?accent:t->background;
            lcd_fill_rect(x,126,108,38,fill);
            /* Center the 12 visible rows above the font's descender space. */
            font_draw_string_box(x,126+(38-12)/2,108,i?"OK":"Cancel",
                                 selected?t->background:t->text_primary,
                                 fill,&font_medium,FONT_ALIGN_CENTER);
        }
    }
    unsigned w=view>=3 ? 2*(view-3) : 0;
    if (w) lcd_fill_rect(60,116,w,3,accent);
    if (w<200) lcd_fill_rect(60+w,116,200-w,3,bg);
}
