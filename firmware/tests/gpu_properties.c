#include "race.h"
#include "quality.h"
#include "voxel.h"
#include "raster.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static scene s;
static island v;
static packet p;
static uint16_t rgb[320],atlas[TEX_WORDS];

static unsigned serial_crc(const packet *line)
{
    uint16_t x=0;
    for (unsigned j=0;j<320;j++) {
        x^=line->data[j];
        for (int bit=0;bit<16;bit++) x=(x<<1)^((x&0x8000)?0x1021:0);
    }
    return x;
}

static void materials(void)
{
    // Transparent panels must blend far to near regardless of submission.
    for (int near_first=0;near_first<2;near_first++) {
        scene_begin(&s,0);
        for (int j=0;j<2;j++) {
            bool near=j^near_first;
            rect(&s,5,0,180,4,near?0x001f:0xf800,near?200:100,GPU_BLEND|GPU_NO_WRITE);
        }
        rect(&s,8,0,10,4,0xffff,300,0);
        encode_line(&s,&p,0);
        assert(reference(&p,rgb,atlas) && p.check==serial_crc(&p));
        assert(rgb[6]==0x380f && rgb[8]==0xffff);
    }
    assert(illuminate(0x4567,32,0xffff,0)==0x4567);
    assert(illuminate(0xf800,32,0x1234,32)==0x1234);
    scene_begin(&s,0x1234);
    lit_triangle(&s,(lit_point){{0,0,300},0xf800},(lit_point){{100,0,200},0x001f},
                 (lit_point){{0,100,100},0xf800},0);
    encode_line(&s,&p,0);
    assert(reference(&p,rgb,atlas));
    assert(rgb[0]==0xf800 && (rgb[50]&31)>=14 && (rgb[98]&31)>=29);
    uint8_t indices[1024]={0};
    uint16_t colors[16]={0x0000,0xeeee};
    scene_begin(&s,0x1234);
    assert(texture(&s,colors,indices));
    indices[100]=17;
    assert(!texture(&s,colors,indices) && s.atlas[64+25]==0);
    mesh_face(&s,(mesh_vertex){{-.2f,0,.5f},0,0},(mesh_vertex){{1,0,2},32,0},
               (mesh_vertex){{0,1,2},0,32},112,GPU_MASK);
    assert(s.num==2);
    for (int n=0;n<4;n++) {
        texture_packet(&s,&p,n);
        assert(reference(&p,rgb,atlas) && p.check==serial_crc(&p));
    }
    for (int y=0;y<240;y++) {
        encode_line(&s,&p,y);
        assert(!s.skipped && p.check==serial_crc(&p));
        assert(reference(&p,rgb,atlas));
        for (int i=0;i<320;i++) assert(rgb[i]==0x1234);
    }
}

static void pixels(void)
{
    scene_begin(&s,0x0001);
    viewport(&s,2,2,40,44);
    // Two blended triangles sharing a diagonal must cover each sample once.
    screen a={0,0,30},b={50,0,30},c={50,50,30},d={0,50,30};
    triangle(&s,a,b,c,65535,GPU_BLEND);
    triangle(&s,c,d,a,65535,GPU_BLEND);
    for (unsigned y=0;y<240;y++) {
        encode_line(&s,&p,y);
        assert(reference(&p,rgb,atlas));
        for (int x=0;x<320;x++)
            assert(rgb[x]==((x>=2 && x<40 && y>=2 && y<44)?0x7bef:1));
        assert(!s.skipped);
    }
    for (int order=0;order<2;order++) {
        scene_begin(&s,0);
        for (int i=0;i<2;i++) {
            bool front=i==order;
            rect(&s,0,0,320,240,front?0xf800:0x001f,front?400:10,0);
        }
        for (unsigned y=0;y<240;y++) {
            encode_line(&s,&p,y);
            assert(reference(&p,rgb,atlas));
            for (int x=0;x<320;x++) assert(rgb[x]==0xf800);
        }
    }
    // Opposite depth gradients cross exactly halfway through a
    // clipped span. Verify both rising and falling slopes.
    for (int dir=0;dir<=1;dir++) {
        scene_begin(&s,0x0001);
        viewport(&s,20,0,80,40);
        rect(&s,0,0,100,10,0x07e0,200,0);
        float z0=dir?300:100,z1=dir?100:300;
        triangle(&s,(screen){0,0,z0},(screen){100,0,z1},(screen){0,100,z0},
                 0xf800,GPU_DEPTH_SLOPE);
        rect(&s,20,0,80,10,0x001f,.25f,0);
        encode_line(&s,&p,0);
        assert(!s.skipped && reference(&p,rgb,atlas));
        for (int x=0;x<100;x++)
            assert(rgb[x]==((x<20 || x>=80)?1:((x>=50)^dir)?0xf800:0x07e0));
    }
    p.data[3]^=1;
    assert(!reference(&p,rgb,atlas));
    scene_begin(&s,0);
    face(&s,(vec3){-1,-1,.3f},(vec3){1,-1,3},(vec3){0,1,3},112,0xffff,0);
    assert(s.num==2);
    face(&s,(vec3){0,0,0},(vec3){0,0,0},(vec3){0,0,0},112,1,0);
    assert(s.num==2);
    triangle(&s,(screen){NAN,0,1},(screen){0,0,1},(screen){5,5,1},0,0);
    assert(s.skipped==1);
    scene_begin(&s,0);
    for (unsigned i=0;i<MAX_TRIS+4;i++) rect(&s,0,0,300,30,1,1,0);
    assert(s.num==MAX_TRIS && s.skipped);
    encode_line(&s,&p,0);
    assert(p.used<=316 && s.live<=MAX_ACTIVE);
}

static void race_cases(void)
{
    unsigned held=0;
    assert(!panel_idle(&held,1,0,1));
    for (unsigned i=0;i<1000;i++) assert(panel_idle(&held,1,0,1));
    assert(!panel_idle(&held,1,1,1)); // new course
    assert(panel_idle(&held,1,0,1));
    assert(!panel_idle(&held,0,0,1));
    assert(!panel_idle(&held,1,0,2)); // island overlay
    assert(!panel_idle(&held,1,0,2)); // last terrain buffer
    assert(panel_idle(&held,1,0,2));
    assert(!panel_idle(&held,0,1,2)); // resume
    frame_rate rate={0};
    for (int i=0;i<20;i++) finish_frame(&rate,25000);
    assert(rate.tenths==400 && !rate.us);
    for (int i=0;i<9;i++) finish_frame(&rate,50000);
    assert(rate.tenths==400);
    finish_frame(&rate,50000);
    assert(rate.tenths==200);
    race r;
    race_init(&r);
    race_tick(&r,0,PAUSE);
    for (int i=0;i<300;i++) race_tick(&r,0,0);
    assert(r.mode==RACING);
    race_tick(&r,0,PAUSE);
    unsigned frozen=r.elapsed;
    for (int i=0;i<300;i++) race_tick(&r,GO,0);
    assert(r.mode==PAUSED && r.elapsed==frozen);
    race_tick(&r,0,PAUSE);
    r.cars[0].x=5.86f;r.cars[0].v=30;
    race_tick(&r,RIGHT,0);
    assert(r.wall_hits==1 && r.cars[0].v<20);
    race_tick(&r,0,RESET_CAR);
    assert(r.recoveries==1 && r.cars[0].v<1);
    r.cars[0].s=TRACK*3;
    race_tick(&r,0,0);
    assert(r.mode==RACING && !r.cars[0].checkpoint);
    race_init(&r);
    race_tick(&r,0,PAUSE);
    for (int i=0;i<12000 && r.mode!=FINISHED;i++) race_tick(&r,race_pilot(&r),0);
    assert(r.mode==FINISHED && r.position==1 && r.passes && r.contacts && r.record);
    unsigned best=r.record;
    race_tick(&r,0,RIGHT);
    assert(r.mode==READY && r.course==1 && !r.record && r.records[0]==best);
    race_tick(&r,0,PAUSE);
    for (int i=0;i<12000 && r.mode!=FINISHED;i++) race_tick(&r,race_pilot(&r),0);
    assert(r.mode==FINISHED && r.position==1 && r.record && r.record!=best);
    unsigned mesa=r.record;
    race_tick(&r,0,LEFT);
    assert(r.mode==READY && !r.course && r.record==best && r.records[1]==mesa);
    race_tick(&r,0,PAUSE);
    assert(r.mode==COUNTDOWN && r.record==best && !r.elapsed);
}

static void world_cases(void)
{
    voxel_begin(&v,1);
    // The interleaved next frame must never change the displayed field.
    voxel_scene(&s,&v);
    for (unsigned i=0;i<8;i++) {
        uint16_t old[VIEW_H][VIEW_W];
        memcpy(old,v.draw,sizeof old);
        v.quality=i%3;
        voxel_prepare(&s,&v,true);
        assert(v.display!=v.draw);
        while (v.next_column<VIEW_W) voxel_column(&v);
        assert(!memcmp(old,v.display,sizeof old));
    }
    for (unsigned i=0;i<2000 && !v.done;i++)
        voxel_tick(&v,voxel_pilot(&v),i%72==0?PAUSE:0);
    assert(v.done && v.record==v.ticks && v.found==SHARDS);
    unsigned best=v.record;
    voxel_tick(&v,0,PAUSE);
    assert(!v.done && v.record==best && v.found==0 && !v.ticks);
    int h=v.height[10][24];
    voxel_tick(&v,0,DIG);
    assert(v.blocks==1 && v.height[10][24]+1==h);
    voxel_tick(&v,0,PLACE);
    assert(!v.blocks && v.height[10][24]==h);
    voxel_tick(&v,0,PAUSE);
    assert(v.vy>0);
    voxel_tick(&v,0,RESET_CAR);
    assert(v.paused);
    voxel_tick(&v,0,NEW_ISLAND);
    assert(!v.paused && v.seed==2 && !v.record);
    for (unsigned i=0;i<2400;i++) {
        voxel_tick(&v,GO|RIGHT,(i%100)==0?PAUSE:0);
        assert(v.x>=1 && v.x<47 && v.z>=1 && v.z<47);
        if (i%32==0) {
            voxel_scene(&s,&v);
            for (int y=0;y<240;y++) {
                encode_line(&s,&p,y);
                assert(reference(&p,rgb,atlas));
            }
            assert(!s.skipped);
        }
    }
}

static void replay_cases(void)
{
    race r;
    for (unsigned c=0;c<COURSES;c++) {
        race_init(&r);r.course=c;r.model=c;
        race_tick(&r,0,128);
        assert(!r.replay);
        race_tick(&r,0,PAUSE);
        for (int i=0;i<2550;i++) race_tick(&r,race_pilot(&r),0);
        assert(r.filmed==300);
        if (c==1) race_tick(&r,0,PAUSE);
        unsigned elapsed=r.elapsed,mode=r.mode;
        car live[4];
        memcpy(live,r.cars,sizeof live);
        race_tick(&r,0,128);
        assert(r.replay);
        unsigned steps=0;
        while (r.replay) {
            assert(r.elapsed==elapsed && r.mode==mode && !memcmp(live,r.cars,sizeof live));
            if (!(steps%7)) {
                race_scene(&s,&r,steps);
                for (int y=0;y<240;y++) {
                    encode_line(&s,&p,y);
                    assert(!s.skipped && reference(&p,rgb,atlas));
                    s.composite(&s,rgb,y);
                }
            }
            race_tick(&r,GO,steps%64==0?256:0);
            assert(++steps<1500);
        }
        assert(steps==1495 && !memcmp(live,r.cars,sizeof live));
        race_tick(&r,0,128);
        race_tick(&r,0,PAUSE);
        assert(!r.replay && r.mode==mode && r.elapsed==elapsed);
    }
    puts("PASS 15-second tape wrap, both angles, manual exit, auto return, frozen physics");
}

int main(void)
{
    governor q={.level=2};
    for (int i=0;i<6;i++) regulate(&q,40000);
    assert(q.level==2);
    regulate(&q,40000);
    assert(q.level==1);
    for (int i=0;i<139;i++) regulate(&q,25000);
    assert(q.level==1);
    regulate(&q,25000);
    assert(q.level==2 && q.changes==2);
    materials();
    pixels();
    race_cases();
    replay_cases();
    world_cases();
    puts("PASS raster, race and island cases");
}
