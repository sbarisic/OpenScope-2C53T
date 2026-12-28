// Long seeded replay of edits, jumps, walls, HUD and overlapping islands.
// Run an optional longer test by passing a number of rendered poses.
#include "voxel.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static scene s;
static island v;
static unsigned seed=0x2032febd,peak,duplicates,edits;

static unsigned noise(void)
{
    seed^=seed<<13;
    seed^=seed>>17;
    seed^=seed<<5;
    return seed;
}

static unsigned mass(void)
{
    unsigned n=v.blocks+3*v.found;
    for (unsigned z=0;z<MAP;z++)
        for (unsigned x=0;x<MAP;x++) {
            assert(v.height[z][x]<=10);
            n+=v.height[z][x];
        }
    return n;
}

static void display(unsigned i)
{
    static uint16_t tex[TEX_WORDS],row[2][WIDTH];
    packet p;
    voxel_prepare(&s,&v,i!=0 && v.draw);
    while (v.next_column<VIEW_W) voxel_column(&v);
    unsigned y=0;
    while (y<HEIGHT) {
        unsigned n=voxel_rows(&v,y);
        assert(n>0 && n<=2 && y+n<=HEIGHT);
        for (unsigned j=0;j<n;j++) {
            encode_line(&s,&p,y+j);
            if (s.skipped || !reference(&p,row[j],tex)) {
                fprintf(stderr,"pose %u row %u seed %u peak %u overflow %u\n",
                        i,y+j,v.seed,s.peak,s.skipped);
                abort();
            }
        }
        if (n==2) {
            assert(!memcmp(row[0],row[1],sizeof row[0]));
            duplicates++;
        }
        y+=n;
    }
    if (s.peak>peak) peak=s.peak;
}

int main(int argc,char **argv)
{
    unsigned poses=argc>1?(unsigned)atoi(argv[1]):300;
    if (!poses || poses>1000000) return 2;
    unsigned baseline=0;
    for (unsigned i=0;i<poses;i++) {
        if (i%60==0) {
            voxel_begin(&v,1+noise()%65535);
            baseline=mass();
        }
        if (i%17==0) {
            // Start looking out from the edge or inside the scenery.
            v.x=1.5f+noise()%(MAP-2);
            v.z=1.5f+noise()%(MAP-2);
            v.y=v.height[(int)v.z][(int)v.x];
            v.yaw=(int)(noise()%620)*.01f-3.1f;
        }
        v.builder=(i/8)%2;
        v.quality=noise()%3;
        v.rate=(noise()&1)?200+noise()%400:0;
        v.battery_warning=(noise()%5)==0;
        v.paused=false;
        for (unsigned tick=0;tick<20;tick++) {
            unsigned before=v.blocks;
            unsigned keys=(noise()&(GO|BRAKE|LEFT|RIGHT|STRAFE_L|STRAFE_R));
            unsigned edge=(noise()%6==0)?(noise()&1?DIG:PLACE):tick?0:PAUSE;
            voxel_tick(&v,keys,edge);
            assert(v.x>=1 && v.x<MAP-1 && v.z>=1 && v.z<MAP-1 && isfinite(v.y));
            assert(v.found<=SHARDS && v.blocks<=99);
            edits+=v.blocks!=before;
        }
        assert(mass()==baseline);
        if (i%7==0) v.paused=true;
        if (i%11==0) v.animation=20;
        display(i);
    }
    printf("PASS %u poses, %u edits, %u identical row pairs, peak %u words\n",
           poses,edits,duplicates,peak);
}
