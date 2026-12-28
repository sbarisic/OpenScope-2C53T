#include "race.h"
#ifdef GPU_RALLY
#include "presets.h"
#include <string.h>
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc,char **argv)
{
    static scene s;
    static race r;
    static packet p;
    static uint16_t rgb[320],atlas[TEX_WORDS];
    unsigned dropped=0,peak=0;
    race_init(&r);
    int target;
#ifdef GPU_RALLY
    // Reproduce a USB racecheck frame including the final car and HUD.
    if (argc>1 && !strcmp(argv[1],"--preset")) {
        char *end;
        if (argc!=3) return 2;
        long index=strtol(argv[2],&end,10);
        if (end==argv[2] || *end || index<0 || index>=24) return 2;
        race_preset(&r,(unsigned)index);
        target=0;
    } else
#endif
    {
        if (argc>2) r.course=argv[2][0]=='p'?2:argv[2][0]=='m'?1:0;
        target=argc>1?atoi(argv[1]):-1;
    }
    for (int tick=0;tick<20000;tick++) {
        if (tick) race_tick(&r,race_pilot(&r),tick==1?PAUSE:0);
        if (target>=0 && tick!=target) continue;
        if (target<0 && tick%40 && r.mode!=FINISHED) continue;
#ifdef GPU_RALLY
        if(argc>3 && argv[3][0]=='s')r.showcase=atoi(argv[3]+1);
        else if(argc>3 && argv[3][0]=='c')r.camera=3;
        else
#endif
        if (argc>3 && tick==target) {
            race_tick(&r,0,128);
            r.playhead=(unsigned)atoi(argv[3]);
            if (argc>4) r.angle=1;
        }
        race_scene(&s,&r,tick);
        if (target>=0) for (unsigned j=0;j<upload_count(&s);j++) {
            texture_packet(&s,&p,j);assert(reference(&p,rgb,atlas));
        }
        for (int y=0;y<240;y++) {
            encode_line(&s,&p,y);
            if (s.skipped && !dropped) fprintf(stderr,"drop tick=%d y=%d n=%d\n",tick,y,p.used);
            dropped+=s.skipped;
            s.skipped=0;
            if (target>=0) {
                assert(reference(&p,rgb,atlas));
                if (s.composite) s.composite(&s,rgb,y);
                fwrite(rgb,2,320,stdout);
            }
        }
        if (s.peak>peak) peak=s.peak;
        if (target>=0) return 0;
        if (r.mode==FINISHED) break;
    }
    printf("elapsed %u pos %u lap %u checkpoint %u walls %u passes %u contacts %u peak %u skipped %u\n",r.elapsed,r.position,r.lap,r.cars[0].checkpoint,r.wall_hits,r.passes,r.contacts,peak,dropped);
#ifdef GPU_RALLY
    assert(r.mode==FINISHED && r.gate==r.cars[0].s/100);
#else
    assert(r.mode==FINISHED && r.lap==3 && r.cars[0].checkpoint==12);
#endif
    return dropped>0;
}
