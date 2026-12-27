/* OpenScope 2C53T - handheld meter picker. */
#pragma once
#include "softkey.h"
#include "font.h"
#include "theme.h"

/* Keep the longer USB and interlock descriptions independent of the tiles. */
static const char *const picker_names[] = {
    "DC Volts", "AC Volts", "DC mA", "DC Amps", "AC mA", "AC Amps",
    "Resistance", "Continuity", "Diode", "Capacitance", "Temperature"
};

/* 16 x 16, most significant bit on the left. Order follows the meter IDs. */
static const uint16_t picker_icons[][16] = {
    { /* DC V */
        0x300c, 0x300c, 0x1818, 0x1818, 0x0c30, 0x0c30, 0x0660, 0x0660,
        0x03c0, 0x0000, 0x0000, 0x7ffe, 0x7ffe, 0x0000, 0x739c, 0x0000 },
    { /* AC V */
        0x300c, 0x300c, 0x1818, 0x1818, 0x0c30, 0x0c30, 0x0660, 0x0660,
        0x03c0, 0x0000, 0x1e00, 0x3300, 0x6186, 0xc0cc, 0x0078, 0x0000 },
    { /* DC mA */
        0x0018, 0x003c, 0x003c, 0xed66, 0xff66, 0x957e, 0x957e, 0x95c3,
        0x95c3, 0x0000, 0x0000, 0x7ffe, 0x7ffe, 0x0000, 0x739c, 0x0000 },
    { /* DC A */
        0x03c0, 0x0660, 0x0660, 0x0c30, 0x0c30, 0x1ff8, 0x1ff8, 0x300c,
        0x300c, 0x0000, 0x0000, 0x7ffe, 0x7ffe, 0x0000, 0x739c, 0x0000 },
    { /* AC mA */
        0x0018, 0x003c, 0x003c, 0xed66, 0xff66, 0x957e, 0x957e, 0x95c3,
        0x95c3, 0x0000, 0x1e00, 0x3300, 0x6186, 0xc0cc, 0x0078, 0x0000 },
    { /* AC A */
        0x03c0, 0x0660, 0x0660, 0x0c30, 0x0c30, 0x1ff8, 0x1ff8, 0x300c,
        0x300c, 0x0000, 0x1e00, 0x3300, 0x6186, 0xc0cc, 0x0078, 0x0000 },
    { /* Resistance */
        0x0000, 0x07e0, 0x1ff8, 0x381c, 0x300c, 0x6006, 0x6006, 0x6006,
        0x6006, 0x300c, 0x381c, 0x1818, 0x1818, 0x7c3e, 0x7c3e, 0x0000 },
    { /* Continuity */
        0x0030, 0x0018, 0x0c0c, 0x0606, 0x0303, 0x3183, 0x1983, 0xd8c3,
        0xd8c3, 0x1983, 0x3183, 0x0303, 0x0606, 0x0c0c, 0x0018, 0x0030 },
    { /* Diode */
        0x0000, 0x0000, 0x1818, 0x1c18, 0x1e18, 0x1f18, 0x1f98, 0xffff,
        0xffff, 0x1f98, 0x1f18, 0x1e18, 0x1c18, 0x1818, 0x0000, 0x0000 },
    { /* Capacitance */
        0x0000, 0x0000, 0x0660, 0x0660, 0x0660, 0x0660, 0x0660, 0xfe7f,
        0xfe7f, 0x0660, 0x0660, 0x0660, 0x0660, 0x0660, 0x0000, 0x0000 },
    { /* Temperature */
        0x0780, 0x0cc0, 0x0cc7, 0x0cc0, 0x0cc6, 0x0fc0, 0x0fc7, 0x0fc0,
        0x0fc6, 0x1860, 0x1b60, 0x1b60, 0x1860, 0x0cc0, 0x0780, 0x0000 },
};
_Static_assert(sizeof picker_names / sizeof *picker_names == METER_SUBMODE_COUNT, "Missing meter label");
_Static_assert(sizeof picker_icons / sizeof *picker_icons == METER_SUBMODE_COUNT, "Missing meter icon");

static void picker_icon(unsigned x, unsigned y, unsigned m, uint16_t fg, uint16_t bg)
{
    /* Expand four rows at a time to bound display task stack usage. */
    uint16_t pixels[4 * 16];
    for (unsigned row = 0; row < 16; row += 4) {
        for (unsigned i = 0; i < 64; ++i)
            pixels[i] = (picker_icons[m][row + i / 16] & (0x8000u >> (i % 16))) ? fg : bg;
        lcd_blit_rect(x, y + row, 16, 4, pixels);
    }
}

/* A view label selects a plain tile. Function tiles include the schematic
 * symbol in the centered width. Only paint each area once on selection. */
static void picker_tile(unsigned x, unsigned y, unsigned w, unsigned h, unsigned m,
                        const char *view_label, bool selected, bool disabled, const theme_t *th)
{
    const char *label = view_label ? view_label : picker_names[m];
    uint16_t bg = selected ? th->highlight : th->status_bar_bg;
    uint16_t fg = disabled ? th->text_secondary : selected ? th->background : th->text_primary;
    unsigned width = font_string_width(label, &font_medium) + (view_label ? 0 : 22);
    unsigned left = width < w ? (w - width) / 2 : 0;
    if (left) lcd_fill_rect(x, y, left, h, bg);
    if (!view_label) {
        unsigned pad = (h - 16) / 2;
        lcd_fill_rect(x + left, y, 16, pad, bg);
        picker_icon(x + left, y + pad, m, selected ? fg : th->highlight, bg);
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
