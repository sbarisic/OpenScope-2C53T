/* Common opaque tile for the meter, instrument modes and radio apps. */
#pragma once
#include <stdbool.h>
#include "lcd.h"
#include "font.h"
#include "theme.h"

static void picker_icon(unsigned x, unsigned y, const uint16_t *icon, uint16_t fg, uint16_t bg)
{
    /* Expand four rows at a time to bound display task stack usage. */
    uint16_t pixels[4 * 16];
    for (unsigned row = 0; row < 16; row += 4) {
        for (unsigned i = 0; i < 64; ++i)
            pixels[i] = (icon[row + i / 16] & (0x8000u >> (i % 16))) ? fg : bg;
        lcd_blit_rect(x, y + row, 16, 4, pixels);
    }
}

/* Center the icon and text as one unit. Each region is painted once. */
static void draw_picker_tile(unsigned x, unsigned y, unsigned w, unsigned h,
                             const char *label, const uint16_t *icon,
                             bool selected, bool disabled, const theme_t *th)
{
    uint16_t bg = selected ? th->highlight : th->status_bar_bg;
    uint16_t fg = selected ? th->background : disabled ? th->text_secondary : th->text_primary;
    unsigned width = font_string_width(label, &font_medium) + (icon ? 22 : 0);
    unsigned left = width < w ? (w - width) / 2 : 0;
    if (left) lcd_fill_rect(x, y, left, h, bg);
    if (icon) {
        unsigned pad = (h - 16) / 2;
        lcd_fill_rect(x + left, y, 16, pad, bg);
        picker_icon(x + left, y + pad, icon, selected || disabled ? fg : th->highlight, bg);
        lcd_fill_rect(x + left, y + pad + 16, 16, h - pad - 16, bg);
        lcd_fill_rect(x + left + 16, y, 6, h, bg);
        left += 22;
    }
    /* Medium capitals occupy the upper 12 pixels of their 16-pixel cell. */
    unsigned top = (h - 12) / 2;
    lcd_fill_rect(x + left, y, w - left, top, bg);
    font_draw_string_box(x + left, y + top, w - left, label, fg, bg, &font_medium, FONT_ALIGN_LEFT);
    unsigned used = top + font_medium.height;
    if (used < h) lcd_fill_rect(x + left, y + used, w - left, h - used, bg);
}
