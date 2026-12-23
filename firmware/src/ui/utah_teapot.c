#include "utah_teapot.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "teapot_mesh.inc"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
_Static_assert(COUNT(vertices) <= 1024, "projection capacity");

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
    for (unsigned i = 0; i < COUNT(vertices); i++) {
        const int16_t *v = vertices[i];
        float x = v[0]*c - v[1]*s, depth = v[0]*s + v[1]*c;
        /* Fixed 15 degree elevation. Positive Y points away from the viewer. */
        t->xy[i][0] = (int16_t)(160.5f + x * (42.0f/1024));
        t->xy[i][1] = (int16_t)(96.5f - (v[2]*0.966f + depth*0.259f)*(42.0f/1024));
        t->depth[i] = (int8_t)((depth*0.966f - v[2]*0.259f)/32);
    }
    for (unsigned i = 0; i < COUNT(edges); i++) line(t, edges[i][0], edges[i][1]);
}

void teapot_row(const teapot_t *t, int y, uint16_t *pixels)
{
    for (unsigned x = 0; x < 320; x++) {
        unsigned mask = 1u << (x & 7);
        pixels[x] = (t->lines[0][y][x>>3] & mask) ? 0x67fe :
                    (t->lines[1][y][x>>3] & mask) ? 0x1b50 : 0x0843;
    }
}
