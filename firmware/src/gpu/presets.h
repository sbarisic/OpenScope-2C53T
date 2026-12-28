#pragma once
#include "voxel.h"

// Identical pilot start points for the console and offline cost model.
// Caller has initialized the game and checked 0..15 or 0..7.
static inline void race_preset(race *r,unsigned pat)
{
    static const uint16_t at[]={0,0,500,1300,2200,4650,7900,8700};
    r->course=pat>>3;
    if (!(pat&7)) return;
    unsigned ticks=pat==15?9200:at[pat&7];
    race_tick(r,0,PAUSE);
    for (unsigned i=0;i<ticks;i++) race_tick(r,race_pilot(r),0);
}

static inline void island_preset(island *v,unsigned pat)
{
    for (unsigned i=0;i<pat*190;i++)
        voxel_tick(v,voxel_pilot(v),i%72==0?PAUSE:0);
}
