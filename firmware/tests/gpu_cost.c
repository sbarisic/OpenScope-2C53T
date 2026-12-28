// Deterministic command and wire cost. No desktop wall-clock timing.
#include "presets.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static scene s;
static island v;
static race r;
static packet p;
static uint16_t tex[TEX_WORDS],rgb[WIDTH];

static void cost(const char *path,unsigned pat,unsigned quality,bool compact)
{
    unsigned samples=0,commands=0,packets=0,active=0,cycles=0;
    for (unsigned i=0;i<upload_count(&s);i++) {
        texture_packet(&s,&p,i);
        assert(reference(&p,rgb,tex));
        commands+=p.used/4;
        packets++;
    }
    for (unsigned y=0;y<HEIGHT;y+=compact?voxel_rows(&v,y):1) {
        encode_line(&s,&p,y);
        if (s.live>active) active=s.live;
        assert(!s.skipped && reference(&p,rgb,tex));
        unsigned end=p.used>p.ready?p.used:p.ready;
        if (end>cycles) cycles=end;
        for (unsigned j=0;j<p.used;j+=4) {
            unsigned op=p.data[j];
            if (op) commands++;
            if (op&0x8000) samples+=(p.data[j+1]&511)-(op&511)+1;
        }
        packets++;
    }
    packets++; // The drain frame carries the final line.
    assert(cycles<=316 && samples>=WIDTH*(packets-1-upload_count(&s)));
    printf("%s,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",path,pat,quality,s.num,
           active,commands,samples,cycles,packets,packets*648);
}

int main(void)
{
    puts("scene,preset,quality,primitives,peak_active,tuples,span_pixels,peak_words,packets,wire_bytes");
    for (unsigned q=0;q<3;q++) {
        for (unsigned pat=0;pat<16;pat++) {
            race_init(&r);
            race_preset(&r,pat);
            r.quality=q;
            race_scene(&s,&r,0);
            cost(r.course?"mesa":"night",pat,q,false);
        }
        for (unsigned pat=0;pat<8;pat++) {
            voxel_begin(&v,1);
            island_preset(&v,pat);
            v.quality=q;
            voxel_scene(&s,&v);
            cost("island",pat,q,false);
            voxel_scene(&s,&v);
            cost("compact",pat,q,true);
        }
    }
    for (unsigned i=0;i<210;i++) {
        demo(&s,i);
        cost("cube",i,2,false);
    }
    return 0;
}
