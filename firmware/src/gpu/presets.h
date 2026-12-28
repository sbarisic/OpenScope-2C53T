#pragma once
#include "voxel.h"

// Identical pilot start points for the console and offline cost model.
// Caller has initialized the game and checked 0..23 or 0..7.
static inline void race_preset(race *r,unsigned pat)
{
#ifdef GPU_RALLY
    static const uint16_t stations[][8]={
        {0,0,110,276,473,583,1340,1830},
        {0,0,410,478,1160,1720,2220,2740},
        {0,0,310,1040,1680,2240,2410,2550}};
    r->course=pat>>3;
    if(!(pat&7)) return;
    if((pat&7)==1) {race_tick(r,0,PAUSE);return;}
    r->model=pat%3;
    rally_inspect(r,stations[r->course][pat&7]);
    if(pat>=21) {
        for(int j=0;j<20;j++)race_tick(r,GO,0);
        race_tick(r,0,128);
        r->angle=pat==22;
    } else {
        r->cars[0].v=r->car.u=18;r->car.rpm=4500;
        if(pat==5 || pat==12)r->camera=1;
        if(pat==11 || pat==19)r->camera=3;
        if(pat==14)r->camera=2;
    }
#else
    static const uint16_t at[]={0,0,500,1300,2200,4650,7900,8700};
    r->course=pat>>3;
    if (!(pat&7)) return;
    unsigned ticks=pat==15?9200:at[pat&7];
    race_tick(r,0,PAUSE);
    for (unsigned i=0;i<ticks;i++) race_tick(r,race_pilot(r),0);
    if (pat>=21) {
        race_tick(r,0,128);
        r->playhead=pat==23?295:120;
        r->angle=pat==22;
    }
#endif
}

static inline void island_preset(island *v,unsigned pat)
{
    for (unsigned i=0;i<pat*190;i++)
        voxel_tick(v,voxel_pilot(v),i%72==0?PAUSE:0);
}
