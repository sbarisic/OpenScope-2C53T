#include "font.h"
#define FONT_MONO_DEFINE
#include "../src/fonts/can_font.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    uint8_t glyph[64];
    for (unsigned i=0;i<94;i++) {
        memset(glyph,255,sizeof glyph);
        unpack_glyph(glyph,i);
        assert(!memcmp(glyph,can_font[i],sizeof glyph));
    }
    printf("PASS AA font, all 94 glyphs match, %zu to %zu bytes\n",
           sizeof can_font,sizeof glyph_bytes+sizeof glyph_offset);
}
