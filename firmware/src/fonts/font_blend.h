/* Four-bit coverage on an RGB565 panel. A zero sample preserves the
 * background exactly, and 15 is the unmodified foreground. */
#pragma once
#include <stdint.h>

static inline uint16_t font_blend(uint16_t bg, uint16_t fg, unsigned a)
{
    unsigned b=15-a;
    unsigned r=((bg>>11)*b+(fg>>11)*a+7)/15;
    unsigned g=(((bg>>5)&63)*b+((fg>>5)&63)*a+7)/15;
    unsigned blue=((bg&31)*b+(fg&31)*a+7)/15;
    return (uint16_t)((r<<11)|(g<<5)|blue);
}

static inline void coverage_palette(uint16_t colors[16], uint16_t bg, uint16_t fg)
{
    for (unsigned a=0;a<16;a++) colors[a]=font_blend(bg,fg,a);
}
