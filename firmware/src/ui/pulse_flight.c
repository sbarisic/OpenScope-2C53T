#include "pulse_flight.h"
#include <stdlib.h>
#include <string.h>

/* Positions and velocities in Q8 pixels and pixels per simulation tick. */
enum { X = 64, RADIUS = 4, GAP = 37, HALF = 10, SPACING = 144 };

static int new_center(flight_t *f, int last)
{
    f->seed = 1664525u * f->seed + 1013904223u;
    int y = last + (int)((f->seed >> 16) % 87) - 43;
    return y < 58 ? 58 : y > 134 ? 134 : y;
}

void flight_init(flight_t *f, uint32_t seed)
{
    *f = (flight_t){ .y = 96*256, .seed = seed };
    memset(f->tail, 96, sizeof f->tail);
    int center = 96;
    for (int i = 0; i < 3; i++) {
        center = new_center(f, center);
        f->gate[i] = (gate_t){ (226 + SPACING*i)*256, center, false };
    }
}

void flight_key(flight_t *f, button_id_t button)
{
    if (button == BTN_OK) {
        if (f->state == FLYING) f->state = PAUSED;
        else if (f->state == PAUSED) f->state = FLYING;
    } else if (button == BTN_UP && f->state != PAUSED) {
        if (f->state == CRASH) flight_init(f, f->seed);
        f->state = FLYING;
        f->velocity = -354;
    }
}

static void step(flight_t *f)
{
    f->velocity += 9;
    f->y += f->velocity;
    int y = f->y / 256;
    memmove(f->tail, f->tail+1, 63);
    f->tail[63] = (uint8_t)y;
    if (y <= RADIUS || y >= 191-RADIUS) f->state = CRASH;
    for (int i = 0; i < 3 && f->state == FLYING; i++) {
        gate_t *g = &f->gate[i];
        g->x -= 166 + (f->score >= 20 ? 120 : (int)f->score*6);
        int x = g->x / 256;
        if (abs(x-X) <= HALF+RADIUS && abs(y-g->center) >= GAP-RADIUS)
            f->state = CRASH;
        if (!g->passed && x < X-HALF-RADIUS) {
            g->passed = true;
            f->score++;
        }
        if (x < -HALF) {
            g->x += 3*SPACING*256;
            g->center = new_center(f, f->gate[(i+2)%3].center);
            g->passed = false;
        }
    }
}

void flight_advance(flight_t *f, unsigned ms)
{
    if (f->state != FLYING) return;
    f->phase += (ms > 100 ? 100 : ms)*120;
    while (f->phase >= 1000 && f->state == FLYING) {
        f->phase -= 1000;
        step(f);
    }
}

#include "theme.h"
void flight_row(const flight_t *f, int y, uint16_t *p)
{
    const theme_t *t=theme_get();
    /* A scope graticule with fine ticks along both axes. */
    for (int x = 0; x < 320; x++) {
        bool tick = (abs(y-96) <= 2 && !(x%8)) || (abs(x-160) <= 2 && !(y%8));
        p[x] = tick ? t->text_secondary : (x == 160 || y == 96) ? t->grid_center :
               (!(x%32) || !(y%32)) ? t->grid : t->background;
    }
    for (int i = 0; i < 3; i++) {
        int d = abs(y-f->gate[i].center) - GAP;
        if (d < 0) continue;
        int cx = f->gate[i].x / 256;
        if (cx > 319+HALF) continue;
        /* Capacitor plates and banded resistors terminate the live rails. */
        for (int x = cx-HALF; x <= cx+HALF; x++) {
            if ((unsigned)x >= 320) continue;
            int k = abs(x-cx);
            if (d < 3 || (d >= 6 && d < 9)) p[x] = t->highlight;
            else if (d >= 15 && d < 41 && k <= 7) {
                if (d == 15 || d == 40 || k == 7) p[x] = t->ch1;
                else if (d == 20 || d == 27 || d == 35) p[x] = t->background;
                else p[x] = x < cx ? t->text_secondary : t->grid_center;
            } else if (d >= 9 && k <= 1) p[x] = t->text_secondary;
        }
    }
    for (int x = 0; x < X; x++) {
        int dy = abs(y-f->tail[x]);
        if (dy <= 1) p[x] = dy ? t->grid_center : t->highlight;
    }
    int dy = y-f->y/256;
    if (abs(dy) <= 8) for (int dx = -8; dx <= 8; dx++) {
        int r2 = dy*dy + dx*dx;
        if (r2 <= 64) p[X+dx] = r2 < 6 ? t->text_primary : r2 <= 16 ? t->highlight :
                               r2 <= 32 ? t->ch1 : t->text_secondary;
    }
}
