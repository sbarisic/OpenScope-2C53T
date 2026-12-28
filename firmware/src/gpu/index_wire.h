#pragma once
#include "raster.h"

// Lossless row palette for the indexed SPI return path. The token is the
// command's slot, plus the same half-bright bit used by the mono texture.
typedef struct { uint16_t rgb[256]; } index_palette;
static inline bool index_build(const packet *p,index_palette *pal)
{
    bool material=false,mono=false;
    for (unsigned i=0;i<p->used;i+=4) {
        unsigned a=p->data[i];
        if ((a&0xfc00)==0x7000) material=true;
        if (!(a&0x8000)) continue;
        if (a&GPU_TEXTURE) mono=true;
        if (material && mono) return false;
        if (a&GPU_INDEXED) {
            if (!material || (a&GPU_BLEND)) return false;
            continue;
        }
        if ((a&(GPU_BLEND|GPU_INDEXED)) || (p->data[i+1]&0x8000)) return false;
        unsigned c=p->data[i+3];
        pal->rgb[i/4]=c;
        if (a&GPU_TEXTURE) pal->rgb[128+i/4]=(c&0xf7de)>>1;
    }
    return true;
}

static inline bool index_fits(const packet *p)
{
    // One final empty command drains the pixel pipeline.
    return p->used<=156 && p->ready<=156;
}

// Undo 160 zero words of XMODEM padding. Each table entry is a nibble
// shifted backward 2560 times with the inverse polynomial recurrence.
// Only called after index_fits verified that the omitted words are empty.
static inline uint16_t index_crc(unsigned crc)
{
    static const uint16_t t[4][16]={
        {0x0000,0x6b47,0xd68e,0xbdc9,0xbd3d,0xd67a,0x6bb3,0x00f4,0x6a5b,0x011c,0xbcd5,0xd792,0xd766,0xbc21,0x01e8,0x6aaf},
        {0x0000,0xd4b6,0xb94d,0x6dfb,0x62bb,0xb60d,0xdbf6,0x0f40,0xc576,0x11c0,0x7c3b,0xa88d,0xa7cd,0x737b,0x1e80,0xca36},
        {0x0000,0x9acd,0x25bb,0xbf76,0x4b76,0xd1bb,0x6ecd,0xf400,0x96ec,0x0c21,0xb357,0x299a,0xdd9a,0x4757,0xf821,0x62ec},
        {0x0000,0x3df9,0x7bf2,0x460b,0xf7e4,0xca1d,0x8c16,0xb1ef,0xffe9,0xc210,0x841b,0xb9e2,0x080d,0x35f4,0x73ff,0x4e06}
    };
    return t[0][crc&15]^t[1][crc>>4&15]^t[2][crc>>8&15]^t[3][crc>>12];
}

static inline void index_expand(uint16_t *dst,const uint16_t *ids,const index_palette *pal)
{
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 4
#endif
    for (unsigned i=0;i<160;i++) {
        unsigned word=ids[i];
        dst[i*2]=pal->rgb[word>>8];
        dst[i*2+1]=pal->rgb[word&255];
    }
}
