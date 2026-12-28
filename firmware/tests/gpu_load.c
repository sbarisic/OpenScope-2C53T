#include "race.h"
#include "voxel.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

// Deliberately keep rivals in shot through every part of the track.
int main(void)
{
    static scene s;
    race r;
    packet line;
    unsigned skipped=0,peak=0,frames=0;
    for (unsigned course=0;course<COURSES;course++)
    for (unsigned step=0;step<TRACK;step++) for (int lane=-1;lane<=1;lane++) {
        race_init(&r);
        r.course=course;
        r.mode=step%7==0?PAUSED:RACING;
        r.steer=lane;
        r.impact=2;
        for (int j=0;j<4;j++) {
            r.cars[j].x=j?(j-2)*3:lane*5;
            r.cars[j].s=step+(j?2+(step%6)+j*(1+step%10):0);
        }
        race_scene(&s,&r,step);
        for (unsigned y=0;y<240;y++) {
            encode_line(&s,&line,y);
            if (s.skipped && !skipped)
                fprintf(stderr,"first skip at %u m, lane %d row %u\n",step,lane,y);
            skipped+=s.skipped;
            s.skipped=0;
        }
        if (peak<s.peak) peak=s.peak;
        frames++;
    }
    printf("crowded grid: frames %u, peak words %u, skipped %u\n",frames,peak,skipped);
    assert(!skipped);
}
