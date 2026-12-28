#include "voxel.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
int main(int argc,char **argv)
{
    static scene s;
    static island v;
    packet p;
    uint16_t rgb[320],atlas[TEX_WORDS]={0};
    int target=argc>1?atoi(argv[1]):-1;
    unsigned skipped=0,peak=0;
    voxel_begin(&v,argc>2?(unsigned)atoi(argv[2]):1);
    if (argc>3) v.paused=true;
    for (int tick=0;tick<2400;tick++) {
        if (target<0?tick%8==0:tick==target) {
            voxel_scene(&s,&v);
            for (int y=0;y<240;y++) {
                encode_line(&s,&p,y);
                if (target>=0) {
                    assert(reference(&p,rgb,atlas));
                    fwrite(rgb,2,320,stdout);
                }
            }
            if (s.peak>peak) peak=s.peak;
            skipped+=s.skipped;
            if (target>=0) return 0;
        }
        if (v.done) break;
        unsigned keys=voxel_pilot(&v);
        voxel_tick(&v,keys,tick%72==0?PAUSE:0);
    }
    printf("gems=%u tick=%u x=%.1f z=%.1f peak=%u dropped=%u\n",v.found,v.ticks,v.x,v.z,peak,skipped);
    return skipped || !v.done;
}
