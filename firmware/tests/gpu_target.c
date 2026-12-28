// On ARM this is a test-only trampoline outside the image. No game or
// renderer objects are linked into it. Every call targets the corresponding
// address in the real Cortex-M4F guest.
#include "graphics.h"
#include "presets.h"

enum { CASES=40 };
struct output {
    unsigned ticks, progress, peak, commands;
    uint16_t pixels[HEIGHT][WIDTH];
    unsigned indexed;
    uint16_t wire[GPU_UPLOADS+HEIGHT+1][1+WIDTH];
};

static void save(uint16_t *dst,const packet *p)
{
    dst[0]=p->check;
    for (unsigned i=0;i<WIDTH;i++) dst[i+1]=p->data[i];
}

unsigned fixture(struct graphics *g,unsigned id,struct output *out)
{
    if (id>=CASES) return 1;
    scene *s=&g->scene;
    packet *p=g->lines;
    // The row overlay borrows this state until the final encode_line.
    race r;
    if (id<24) {
        race_init(&r);
        race_preset(&r,id);
        r.guide=id&1;
        race_scene(s,&r,r.elapsed);
        out->ticks=r.elapsed;
        out->progress=r.lap*100+r.position;
    } else if (id<32) {
#ifdef GPU_RALLY
        city *v=&g->voxel;
        city_begin(v);
        city_preset(v,id-24);
        city_scene(s,v);
        out->ticks=v->ticks;
        out->progress=v->jobs;
#else
        island *v=&g->voxel;
        voxel_begin(v,1);
        island_preset(v,id-24);
        voxel_scene(s,v);
        out->ticks=v->ticks;
        out->progress=v->found;
#endif
    } else {
        unsigned tick=(id-32)*29;
        demo(s,tick);
        out->ticks=tick;
        out->progress=0;
    }
    out->indexed=upload_count(s);
    if (out->indexed) {
        for (unsigned i=0;i<out->indexed;i++) {
            texture_packet(s,p,i);
            save(out->wire[GPU_UPLOADS-out->indexed+i],p);
            if (!reference(p,g->ref,g->tex)) return 2;
        }
    }
    for (unsigned y=0;y<HEIGHT;y++) {
        encode_line(s,p,y);
        save(out->wire[GPU_UPLOADS+y],p);
        if (s->skipped || !reference(p,out->pixels[y],g->tex)) return 3+y;
    }
    encode_line(s,p,HEIGHT);
    save(out->wire[GPU_UPLOADS+HEIGHT],p);
    out->peak=s->peak;
    out->commands=s->commands;
    return 0;
}

#ifndef TARGET_FIXTURE
#include <stdio.h>
int main(void)
{
    static struct graphics g;
    static struct output out;
    for (unsigned i=0;i<CASES;i++) {
        if (fixture(&g,i,&out) || fwrite(&out,sizeof out,1,stdout)!=1)
            return 1;
    }
    return 0;
}
#endif
