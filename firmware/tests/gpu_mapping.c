// Compare the interpolator to independent double precision perspective
// coordinates at the centers of the pixels of a two-triangle test panel.
#include "raster.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static scene s;
static packet p;
static unsigned peak,covered,mismatch,words;
static double worst,total;
static uint16_t rgb[WIDTH],tex[TEX_WORDS];

static mesh_vertex corner(int x,int y,float z)
{
    return (mesh_vertex){{(x-160)*z/168,(120-y)*z/168,z},
                         x?48:-16,y==32?0:32};
}

static void panel(float a,float b)
{
    scene_begin(&s,0);
    uint8_t grid[1024];
    uint16_t palette[16]={0,0x2104,0xfffc};
    for (unsigned i=0;i<1024;i++) grid[i]=1+(((i>>5)^i)>>2&1);
    assert(texture(&s,palette,grid));
    mesh_vertex tl=corner(0,32,a),tr=corner(WIDTH,32,b);
    mesh_vertex bl=corner(0,208,a),br=corner(WIDTH,208,b);
    mesh_face(&s,tl,bl,br,120,0);
    mesh_face(&s,tl,tr,br,120,0);
    assert(s.num==2);
    memcpy(tex,s.atlas,sizeof tex);
    for (unsigned y=0;y<240;y++) {
        encode_line(&s,&p,y);
        assert(!s.skipped && reference(&p,rgb,tex));
        if (y<32 || y>=208) continue;
        words+=p.used;
        int u=0,v=0,du=0,dv=0;
        unsigned n=0;
        for (unsigned k=0;k<p.used;k+=4) {
            unsigned op=p.data[k];
            if (op==0x4000) {
                u=(int16_t)p.data[k+1];
                du=(int16_t)p.data[k+2];
                v=(int16_t)p.data[k+3];
            } else if (op==0x6000) dv=(int16_t)p.data[k+1];
            if (!(op&GPU_INDEXED) || !(op&0x8000)) continue;
            for (unsigned x=op&511;x<=(p.data[k+1]&511);x++,u+=du,v+=dv) {
                double h=(x+.5)/WIDTH,t=(y+.5-32)/176;
                double iz=(1-h)/a+h/b;
                double ideal_u=64*(h/b)/iz-16;
                double ideal_v=32*(t>h ? (t-h)/a+h/b : t/b)/iz;
                double error=fmax(fabs(ideal_u-u/256.),fabs(ideal_v-v/256.));
                total+=error;
                if (error>worst) worst=error;
                int tx=(int)floor(ideal_u)&31,ty=(int)floor(ideal_v)&31;
                if (palette[grid[ty*32+tx]]!=rgb[x]) mismatch++;
                assert(rgb[x]);
                n++;
            }
        }
        assert(n==WIDTH);
        covered+=n;
    }
    if (s.peak>peak) peak=s.peak;
}

int main(void)
{
    for (unsigned i=1;i<=8;i*=2) {
        for (unsigned distance=2;distance<=128;distance*=8) {
            panel(distance,distance*i);
            panel(distance*i,distance);
        }
    }
    printf("Mapping: %u samples, %.4f texels mean, %.4f peak, %.3f%% checker mismatch, %u words, %u peak\n",
           covered,total/covered,worst,100.*mismatch/covered,words,peak);
    assert(covered==1351680 && total/covered<.06 && worst<.21);
    assert(100.*mismatch/covered<1.5 && peak<=280);
    return 0;
}
