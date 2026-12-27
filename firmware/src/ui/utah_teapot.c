#include "utah_teapot.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "teapot_packed.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
_Static_assert(COUNT(codes) <= 1024, "projection capacity");

static void line(teapot_t *t, unsigned a, unsigned b)
{
    int x = t->xy[a][0], y = t->xy[a][1];
    int x1 = t->xy[b][0], y1 = t->xy[b][1];
    int dx = abs(x1-x), dy = -abs(y1-y), err = dx+dy;
    int side = t->depth[a] + t->depth[b] > 0;
    for (;;) {
        if ((unsigned)x < 320 && (unsigned)y < 192)
            t->lines[side][y][x >> 3] |= 1u << (x & 7);
        if (x == x1 && y == y1) break;
        int e = 2*err;
        if (e >= dy) { err += dy; x += x < x1 ? 1 : -1; }
        if (e <= dx) { err += dx; y += y < y1 ? 1 : -1; }
    }
}

void teapot_project(teapot_t *t, uint32_t ms)
{
    float angle = (ms % 8000) * (6.2831853f / 8000.0f);
    float c = cosf(angle), s = sinf(angle);
    memset(t->lines, 0, sizeof t->lines);
    for (unsigned i = 0; i < COUNT(codes); i++) {
        unsigned code = codes[i], swap = (code >> 8) & 1;
        const int16_t *v = points[code & 255];
        int vx = code & 512 ? -v[swap] : v[swap];
        int vy = code & 1024 ? -v[!swap] : v[!swap];
        float x = vx*c - vy*s, depth = vx*s + vy*c;
        /* Fixed 15 degree elevation. Positive Y points away from the viewer. */
        t->xy[i][0] = (int16_t)(160.5f + x * (42.0f/1024));
        t->xy[i][1] = (int16_t)(96.5f - (v[2]*0.966f + depth*0.259f)*(42.0f/1024));
        t->depth[i] = (int8_t)((depth*0.966f - v[2]*0.259f)/32);
    }
    /* Each edge ORs into a bit plane, so edge order does not affect depth. */
    for (unsigned i = 0; i < COUNT(codes); i++)
        for (unsigned mask = codes[i] >> 11; mask; mask &= mask-1)
            line(t, i, i + offsets[__builtin_ctz(mask)]);
    for (unsigned i = 0; i < COUNT(other); i++) line(t, other[i][0], other[i][1]);
}

#include "theme.h"
void teapot_row(const teapot_t *t, int y, uint16_t *pixels)
{
    const theme_t *colors=theme_get();
    for (unsigned x = 0; x < 320; x++) {
        unsigned mask = 1u << (x & 7);
        pixels[x] = (t->lines[0][y][x>>3] & mask) ? colors->highlight :
                    (t->lines[1][y][x>>3] & mask) ? colors->text_secondary : colors->background;
    }
}
