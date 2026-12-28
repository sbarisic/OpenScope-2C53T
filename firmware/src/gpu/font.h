#pragma once
#include <stdint.h>
#include "gpu_font_data.h"

// No persistent cache. Fault and launcher text must work during a game,
// FPGA setup or staging, all of which own the transfer buffer.
static inline void unpack_glyph(uint8_t pixels[64],unsigned index)
{
    const uint8_t *mask=glyph_bytes+glyph_offset[index],*data=mask+8;
    for (unsigned i=0;i<64;i++)
        pixels[i]=(mask[i>>3]&(1u<<(i&7))) ? *data++ : 0;
}
