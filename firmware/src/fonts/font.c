/*
 * OpenScope 2C53T - Font Rendering Engine
 *
 * Renders variable-width bitmap fonts to the ST7789V LCD.
 * Supports opaque (fg+bg) and transparent (fg only) drawing modes.
 */

#include "font.h"
#include "lcd.h"
#include "font_blend.h"

const uint8_t font_ascii_map[95] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
    16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
    32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,
    48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63,
    64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79,
    80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94,
};
#include <string.h>

/* Look up glyph index for an ASCII character. Returns 0xFF if not found. */
static uint8_t font_glyph_index(char c, const font_t *font)
{
    uint8_t code = (uint8_t)c;
    if (code < font->first_char || code > font->last_char)
        return 0xFF;
    return font->charmap[code - font->first_char];
}

/* One band of an opaque glyph, expanded to RGB565 before it is blitted.
 * Static, not on the stack: the display task's stack is sized for its
 * callers, and only one task draws to the LCD at a time (the bus could not be
 * shared either). 256 pixels: a whole glyph for the 12-24 px fonts, about
 * four rows of the 70 px meter digits. Every glyph is narrower than this. */
#define FONT_BAND_PX 256u
static uint16_t font_band[FONT_BAND_PX];

/* The UI fonts store pairs of pixels per byte, left first. Large numeric
 * glyphs use runs of up to 16 identical coverages across rows and bands.
 * Keep a cursor local to the draw so differential updates can walk the
 * previous and current glyphs in lockstep. */
typedef struct {
    const uint8_t *next;
    uint8_t remaining, alpha;
    enum { MONO, PAIRS, RUNS } format;
} glyph_cursor;

static glyph_cursor glyph_begin(const font_t *f, unsigned i)
{
    const uint8_t *start=f->data+f->offsets[i];
    if (i>=f->aa_count) return (glyph_cursor){start,0,0,MONO};
#ifdef FONT_CROP
    /* For packed pairs the two counters mean blank rows before the ink
     * and number of stored rows. An empty glyph has no stored rows. */
    if (f->rle==FONT_TRIMMED)
        return (glyph_cursor){start+2,start[0],start[1],PAIRS};
#endif
    return (glyph_cursor){start,0,f->height,f->rle ? RUNS : PAIRS};
}

/* Read every packed byte only once. The flash beyond 0x08020000 has a
 * large read penalty on this MCU. A null palette yields raw coverage. */
static void glyph_row(glyph_cursor *g, unsigned width, const uint16_t *palette, uint16_t *out)
{
    if (g->format==PAIRS) {
#ifdef FONT_CROP
        if (g->remaining || !g->alpha) {
            if (g->remaining) g->remaining--;
            uint16_t pixel=palette ? palette[0] : 0;
            while (width--) *out++=pixel;
            return;
        }
        g->alpha--;
#endif
        while (width>=2) {
            unsigned pair=*g->next++;
            *out++=palette ? palette[pair>>4] : pair>>4;
            *out++=palette ? palette[pair&15] : pair&15;
            width-=2;
        }
        if (width) {
            unsigned a=*g->next++ >> 4;
            *out=palette ? palette[a] : a;
        }
    } else if (g->format==RUNS) {
        while (width) {
            if (!g->remaining) {
                unsigned v=*g->next++;
                g->remaining=1+(v>>4);
                g->alpha=v&15;
            }
            unsigned n=g->remaining<width ? g->remaining : width;
            g->remaining-=n;
            width-=n;
            uint16_t pixel=palette ? palette[g->alpha] : g->alpha;
            while (n--) *out++=pixel;
        }
    } else {
        unsigned bits=0;
        for (unsigned x=0;x<width;x++) {
            if (!(x&7)) bits=*g->next++;
            unsigned a=(bits&128) ? 15 : 0;
            *out++=palette ? palette[a] : a;
            bits<<=1;
        }
    }
}

/* Standalone host fixtures can omit the LCD shadow. */
extern uint16_t lcd_shadow_pixel(uint16_t x, uint16_t y) __attribute__((weak));

uint8_t font_draw_char(uint16_t x, uint16_t y, char c,
                       uint16_t fg, uint16_t bg, const font_t *font)
{
    uint8_t idx=font_glyph_index(c,font);
    if (idx>=font->num_glyphs) return font->height/3;
    unsigned width=font->widths[idx], advance=font->advances[idx];
    if (x+width>LCD_WIDTH || y+font->height>LCD_HEIGHT) return advance;

    glyph_cursor g=glyph_begin(font,idx);
    if (fg==bg) {
        for (unsigned r=0;r<font->height;r++) {
            glyph_row(&g,width,NULL,font_band);
            for (unsigned j=0;j<width;j++) {
                unsigned a=font_band[j];
                if (!a) continue;
                uint16_t pixel=fg;
                if (a<15 && lcd_shadow_pixel)
                    pixel=font_blend(lcd_shadow_pixel(x+j,y+r),fg,a);
                lcd_set_pixel(x+j,y+r,pixel);
            }
        }
        return advance;
    }

    if (width) {
        uint16_t palette[16];
        coverage_palette(palette,bg,fg);
        unsigned band=FONT_BAND_PX/width;
        for (unsigned row=0;row<font->height;row+=band) {
            unsigned n=font->height-row;
            if (n>band) n=band;
            for (unsigned j=0;j<n;j++)
                glyph_row(&g,width,palette,font_band+j*width);
            lcd_blit_rect(x,y+row,width,n,font_band);
        }
    }
    if (advance>width && x+advance<=LCD_WIDTH)
        lcd_fill_rect(x+width,y,advance-width,font->height,bg);
    return advance;
}

void font_column_alpha(const char *str, uint16_t dx, const font_t *font, uint8_t *alpha)
{
    memset(alpha,0,font->height);
    unsigned gx=0;
    for (; *str && gx<=dx; str++) {
        unsigned i=font_glyph_index(*str,font);
        if (i>=font->num_glyphs) {
            gx+=font->height/3;
            continue;
        }
        unsigned width=font->widths[i], col=dx-gx;
        if (col<width) {
            glyph_cursor g=glyph_begin(font,i);
            if (g.format==PAIRS) {
                unsigned stride=(width+1)/2;
                for (unsigned r=0;r<g.alpha;r++) {
                    unsigned pair=g.next[r*stride+col/2];
                    unsigned a=(col&1) ? pair&15 : pair>>4;
                    if (a>alpha[g.remaining+r]) alpha[g.remaining+r]=a;
                }
                gx+=font->advances[i];
                continue;
            }
            for (unsigned r=0;r<font->height;r++) {
                unsigned a;
                if (g.format==MONO) {
                    a=(g.next[r*((width+7)/8)+col/8]&(128u>>(col&7))) ? 15 : 0;
                } else {
                    glyph_row(&g,width,NULL,font_band);
                    a=font_band[col];
                }
                if (a>alpha[r]) alpha[r]=a;
            }
        }
        gx+=font->advances[i];
    }
}

uint32_t font_string_column(const char *str, uint16_t dx, const font_t *font)
{
    if (font->height>32) return 0;
    uint8_t alpha[32];
    font_column_alpha(str,dx,font,alpha);
    uint32_t bits=0;
    for (unsigned r=0;r<font->height;r++)
        if (alpha[r]) bits|=1u<<r;
    return bits;
}

uint16_t font_draw_string(uint16_t x, uint16_t y, const char *str,
                          uint16_t fg, uint16_t bg, const font_t *font)
{
    uint16_t start_x = x;
    while (*str) {
        /* Per-glyph clipping lives in font_draw_char() (it skips a glyph
         * that would pass the right edge and still returns its advance).
         * This used to break out early on `x + font->height > LCD_WIDTH`,
         * a "rough overflow check" that priced every glyph at the font
         * height (12 px in font_small): a label right-aligned to x = 318
         * lost its last glyph, seen on the bench as `24.9kH` on the FFT
         * axis (2026-09-22). */
        if (x >= LCD_WIDTH)
            break;
        x += font_draw_char(x, y, *str, fg, bg, font);
        str++;
    }
    return x - start_x;
}

uint16_t font_string_width(const char *str, const font_t *font)
{
    uint16_t width = 0;
    while (*str) {
        uint8_t idx = font_glyph_index(*str, font);
        if (idx != 0xFF && idx < font->num_glyphs) {
            width += font->advances[idx];
        } else {
            width += font->height / 3;
        }
        str++;
    }
    return width;
}

uint16_t font_draw_string_right(uint16_t x_right, uint16_t y, const char *str,
                                uint16_t fg, uint16_t bg, const font_t *font)
{
    uint16_t w = font_string_width(str, font);
    uint16_t x = (x_right >= w) ? x_right - w : 0;
    return font_draw_string(x, y, str, fg, bg, font);
}

uint16_t font_draw_string_center(uint16_t x_center, uint16_t y, const char *str,
                                 uint16_t fg, uint16_t bg, const font_t *font)
{
    uint16_t w = font_string_width(str, font);
    uint16_t x = (x_center >= w / 2) ? x_center - w / 2 : 0;
    return font_draw_string(x, y, str, fg, bg, font);
}

uint16_t font_draw_string_box(uint16_t x, uint16_t y, uint16_t w, const char *str,
                              uint16_t fg, uint16_t bg, const font_t *font,
                              uint8_t align)
{
    if (w == 0 || x >= LCD_WIDTH) return 0;
    if (x + w > LCD_WIDTH) w = LCD_WIDTH - x;
    uint8_t h = font->height;

    /* Width that fits: whole glyphs only. */
    uint16_t tw = 0;
    const char *end = str;
    while (*end) {
        uint8_t idx = font_glyph_index(*end, font);
        uint16_t adv = (idx != 0xFF && idx < font->num_glyphs)
                       ? font->advances[idx] : (uint16_t)(font->height / 3);
        if (tw + adv > w) break;
        tw += adv;
        end++;
    }

    uint16_t lead = 0;
    if (align == FONT_ALIGN_RIGHT)       lead = w - tw;
    else if (align == FONT_ALIGN_CENTER) lead = (w - tw) / 2;

    if (lead) lcd_fill_rect(x, y, lead, h, bg);
    uint16_t cx = x + lead;
    for (const char *p = str; p < end; p++) {
        uint8_t idx = font_glyph_index(*p, font);
        if (idx == 0xFF || idx >= font->num_glyphs) {
            uint16_t adv = font->height / 3;
            lcd_fill_rect(cx, y, adv, h, bg);
            cx += adv;
            continue;
        }
        uint8_t gw  = font->widths[idx];
        uint8_t adv = font->advances[idx];
        font_draw_char(cx, y, *p, fg, (fg == bg) ? (uint16_t)~fg : bg, font);
        if (adv > gw) lcd_fill_rect(cx + gw, y, adv - gw, h, bg);
        cx += adv;
    }
    if (cx < x + w) lcd_fill_rect(cx, y, (uint16_t)(x + w - cx), h, bg);
    return tw;
}

bool font_has_glyphs(const char *str, const font_t *font)
{
    for (; *str; str++) {
        uint8_t idx = font_glyph_index(*str, font);
        if (idx == 0xFF || idx >= font->num_glyphs) return false;
    }
    return true;
}

/* Compare actual RGB565 output. Even a change between two partial shades
 * must be sent, while shades quantized to the same colour need no writes.
 * A contiguous run of changed pixels takes one window regardless of colour. */
static void patch_glyph(uint16_t x, uint16_t y, uint8_t a, uint8_t b,
                        uint16_t fg, uint16_t bg, const font_t *font)
{
    unsigned width=font->widths[b];
    glyph_cursor old=glyph_begin(font,a), now=glyph_begin(font,b);
    uint16_t palette[16], *before=font_band, *after=font_band+width;
    coverage_palette(palette,bg,fg);
    for (unsigned r=0;r<font->height;r++) {
        glyph_row(&old,width,palette,before);
        glyph_row(&now,width,palette,after);
        unsigned col=0;
        while (col<width) {
            while (col<width && before[col]==after[col]) col++;
            unsigned start=col;
            while (col<width && before[col]!=after[col]) col++;
            if (col>start) lcd_blit_rect(x+start,y+r,col-start,1,after+start);
        }
    }
}

uint16_t font_update_string_box(uint16_t x, uint16_t y, uint16_t w,
                                const char *prev, const char *str, uint16_t fg,
                                uint16_t bg, const font_t *font, uint8_t align)
{
    /* Validate the entire layout before touching the panel. In particular,
     * a moving decimal point can shift digits whose characters didn't change. */
    unsigned tw = 0;
    if (!prev || fg == bg || x + w > LCD_WIDTH || y + font->height > LCD_HEIGHT)
        goto repaint;
    unsigned i = 0;
    for (; prev[i] && str[i]; ++i) {
        uint8_t a = font_glyph_index(prev[i], font);
        uint8_t b = font_glyph_index(str[i], font);
        if (a >= font->num_glyphs || b >= font->num_glyphs ||
            font->advances[a] != font->advances[b] ||
            font->widths[a] != font->widths[b] ||
            font->widths[b] > FONT_BAND_PX/2 ||
            font->widths[b] > font->advances[b])
            goto repaint;
        tw += font->advances[b];
        if (tw > w) goto repaint;
    }
    if (prev[i] || str[i]) goto repaint;

    uint16_t cx = x;
    if (align == FONT_ALIGN_RIGHT) cx += w - tw;
    if (align == FONT_ALIGN_CENTER) cx += (w - tw) / 2;
    for (i = 0; str[i]; ++i) {
        uint8_t b = font_glyph_index(str[i], font);
        if (prev[i] != str[i])
            patch_glyph(cx, y, font_glyph_index(prev[i], font), b, fg, bg, font);
        cx += font->advances[b];
    }
    return tw;

repaint:
    return font_draw_string_box(x, y, w, str, fg, bg, font, align);
}
