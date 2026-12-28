// Compare the encoder's pad skip to a full packet at every prefix length.
// Keep the private helpers out of the public drawing API.
#include "raster.c"
#include <assert.h>
#include <stdio.h>
// Exercise hidden-facet elimination and adjacent triangle merging against
// independent per-pixel Z updates, including ties and later occlusion.
static void crowded(void)
{
    unsigned seed=512;
    for (unsigned row=0;row<500;row++) {
        packet q={0};
        uint16_t rgb[WIDTH]={0},depth[WIDTH]={0},actual[WIDTH],tex[TEX_WORDS]={0};
        assert(span(&q,0,WIDTH,0,0,0,0));
        for (unsigned i=0;i<120;i++) {
            seed=seed*1664525u+1013904223u;
            unsigned x=seed%230,w=2+(seed>>16)%88;
            unsigned z=1+(seed>>24)%12;
            unsigned color=seed>>12&65535;
            assert(span(&q,x,x+w/2,z,color,0,row));
            assert(span(&q,x+w/2,x+w,z,color,0,row));
            for (unsigned j=x;j<x+w;j++) if (depth[j]<=z) {
                depth[j]=z;
                rgb[j]=color;
            }
            if (i%16==15) compact_opaque(&q);
        }
        q.check=wire_crc(&q,q.used);
        assert(q.ready<=316 && reference(&q,actual,tex));
        assert(!memcmp(rgb,actual,sizeof rgb));
    }
    puts("PASS 500 dense scanlines against independent depth and color");
}

int main(void)
{
    crowded();
    packet p;
    unsigned seed=1;
    for (unsigned n=0;n<=320;n++) for (int j=0;j<200;j++) {
        memset(&p,0,sizeof p);
        for (unsigned i=0;i<n;i++) {
            seed=seed*1664525u+1013904223u;
            p.data[i]=seed>>16;
        }
        p.check=wire_crc(&p,n);
        assert(wire_crc(&p,320)==p.check);
        if (n<320) {
            p.data[319]=1u<<(j&15);
            assert(wire_crc(&p,320)!=p.check);
        }
    }
    puts("PASS 64,200 padded packets and 64,000 changed tail checks");
}
