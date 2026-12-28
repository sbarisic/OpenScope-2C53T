#include "raster.h"
#include "voxel.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc,char **argv)
{
    static scene s;
    static uint16_t tex[TEX_WORDS],rgb[320];
    packet p;
    unsigned frame=argc>1?atoi(argv[1]):0;
    static race r;
    static island v;
    if (argc>2 && (argv[2][0]=='r' || argv[2][0]=='m' || argv[2][0]=='p')) {
        race_init(&r);
        r.course=argv[2][0]=='p'?2:argv[2][0]=='m';
        race_tick(&r,0,PAUSE);
        for (unsigned i=0;i<frame;i++) race_tick(&r,race_pilot(&r),0);
        race_scene(&s,&r,frame);
    } else if (argc>2 && argv[2][0]=='v') {
        voxel_begin(&v,1);
        for (unsigned i=0;i<frame;i++) voxel_tick(&v,voxel_pilot(&v),i%72==0?PAUSE:0);
        voxel_scene(&s,&v);
    } else demo(&s,frame);
    for (unsigned i=0;i<GPU_UPLOADS;i++) {
        texture_packet(&s,&p,i);
        assert(reference(&p,rgb,tex));
        printf("%04x\n",p.check);
        for (int j=0;j<320;j++) printf("%04x\n",p.data[j]);
    }
    for (unsigned y=0;y<240;y++) {
        encode_line(&s,&p,y);
        assert(!s.skipped && reference(&p,rgb,tex));
        printf("%04x\n",p.check);
        for (int i=0;i<320;i++) printf("%04x\n",p.data[i]);
        for (int i=0;i<320;i++) printf("%04x\n",rgb[i]);
    }
    return 0;
}
