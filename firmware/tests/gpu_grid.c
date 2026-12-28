// Sweep the race from both sides with opponents in the same camera
// slice. Use a fixed integer sequence so any failing row is repeatable.
#include "race.h"
#include <stdio.h>
#include <stdlib.h>

static unsigned seed=401;
static unsigned pick(unsigned limit)
{
    seed=1664525u*seed+1013904223u;
    return (seed>>8)%limit;
}

int main(int argc,char **argv)
{
    unsigned count=argc>1?(unsigned)atoi(argv[1]):3000;
    unsigned skipped=0,peak=0;
    static scene s;
    packet line;
    race r;
    for (unsigned i=0;i<count;i++) {
        unsigned initial=seed;
        race_init(&r);
        r.model=i%3;
        r.mode=pick(6)==0?PAUSED:RACING;
        r.course=pick(COURSES);
        r.quality=pick(3);
        r.rate=i%2?386:0;
        r.steer=pick(101)*.02f-1;
        r.impact=pick(2);r.braking=i%7==0;
        r.guide=i%2;
        r.cars[0].s=pick(148000)*.01f;
        r.cars[0].x=pick(1171)*.01f-5.85f;
        float g=pick(3200)*.01f+1;
        for (int j=1;j<=3;j++) {
            r.cars[j].x=(j-2)*2.1f+pick(180)*.01f-.9f;
            r.cars[j].s=r.cars[0].s+g+pick(120)*.01f;
        }
        if (argc>2) {
            static const unsigned edge[]={0,240,570,573,796,810,980,1479};
            float shift=(int)(i%31)-15;
            r.cars[0].s=edge[i%8]+shift*.03f+TRACK;
            r.pitch=shift*.08f;r.cars[0].v=i%60;
            r.load=r.steer;r.follow=r.cars[0].x;
            for (int j=1;j<=3;j++) {
                r.cars[j].s=r.cars[0].s+(j==1?11.25f:j==2?27.25f:44.25f)+shift*.14f;
                r.lod[j]=j-(i%2);
            }
        }
        race_scene(&s,&r,i);
        for (unsigned y=0;y<240;y++) {
            encode_line(&s,&line,y);
            if (s.skipped) {
                if (skipped<5)
                    fprintf(stderr,"drop seed %u course %u %.2fm gap %.1f x %.1f y %u\n",
                        initial,r.course,r.cars[0].s,g,r.cars[0].x,y);
                skipped++;
                break;
            }
        }
        if (s.peak>peak) peak=s.peak;
    }
    printf("Close formation: frames %u, peak %u, dropped %u\n",count,peak,skipped);
    return !!skipped;
}
