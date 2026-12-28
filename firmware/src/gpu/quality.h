#pragma once
#include <stdint.h>

// The LCD retains its image. A paused or finished island needs a second
// transfer for the one-frame-late terrain. The race has no lagged layer.
// Bounded benchmarks intentionally render the same scene repeatedly.
static inline int panel_idle(unsigned *frames,int still,int changed,unsigned settle)
{
    if (!still || changed) *frames=0;
    if (!still) return 0;
    if (*frames>=settle) return 1;
    (*frames)++;
    return 0;
}

// Keep the panel and HUD at native resolution. Reduce scene work after
// a quarter second of overload. Require several seconds of headroom to
// restore one step. Long USB pauses don't count as sustained pressure.
typedef struct { unsigned level,slow,fast,changes; } governor;

// Average actual completed transfers over at least half a second.
// Keep the result in tenths of a frame per second and hold between windows.
typedef struct { unsigned us,frames,tenths; } frame_rate;
static inline void finish_frame(frame_rate *m,unsigned us)
{
    m->us+=us;
    m->frames++;
    if (m->us>=500000) {
        m->tenths=(unsigned)(((uint64_t)m->frames*10000000+m->us/2)/m->us);
        m->frames=m->us=0;
    }
}

static inline void regulate(governor *q,unsigned us)
{
    if (us>100000) us=100000;
    q->slow=us>33333?q->slow+us:0;
    q->fast=us<29500?q->fast+us:0;
    if (q->slow>=250000) {
        if (q->level) {q->level--;q->changes++;}
        q->slow=0;
    }
    if (q->fast>=3500000) {
        if (q->level<2) {q->level++;q->changes++;}
        q->fast=0;
    }
}
