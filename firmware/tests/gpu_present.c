// Execute the real submission code with deferred LCD writes. Holding each
// DMA source until the next transfer catches premature reuse and parity bugs.
#include "graphics.h"
#define TARGET_FIXTURE
#include "gpu_target.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned system_core_clock=240000000;
struct result run;
race game;
bool snapshot;
static uint16_t original[500][76800];
static bool usb_debug_raw_write(const uint8_t *d,unsigned n);
#include "gpu_panel.h"
static unsigned rows;
static bool usb_debug_raw_write(const uint8_t *d,unsigned n)
{
    assert(n==642 && rows<240 && d[0]==rows && !d[1]);
    memcpy(pixels+rows*WIDTH,d+2,640);
    rows++;
    return true;
}

static unsigned route(unsigned path,unsigned quality)
{
    memset(&run,0,sizeof run);
    run.path=path;
    run.budget.level=quality;
    voxel_begin(world(),1);
    for (unsigned i=0;i<500;i++) {
        unsigned tick=i*3;
        for (int j=0;j<3;j++)
            voxel_tick(world(),voxel_pilot(world()),(tick+j)%72==0?PAUSE:0);
        world()->battery_warning=(i%21)<5;
        if (i==90 || i==96) voxel_tick(world(),0,RESET_CAR);
        assert(present() && !draining && written==76800 && !run.stalls);
        if (path==ISLAND) memcpy(original[i],pixels,sizeof pixels);
        else if (memcmp(original[i],pixels,sizeof pixels)) {
            fprintf(stderr,"first diff frame %u overlap %d\n",i,overlap);
            abort();
        }
        run.frames++;
    }
    return run.packets;
}

// Each sampled row must match normal rendering even if a triangle
// started in a skipped row. Check every source pixel and its copies.
static void race_sweep(void)
{
    unsigned seed=111;
    for (unsigned i=0;i<900;i++) {
        race_init(&game);
        seed=seed*1664525u+1013904223u;
        game.cars[0].s=seed%TRACK;
        game.cars[0].x=(int)(seed%11)-5;
        for (int j=1;j<4;j++) game.cars[j].s+=game.cars[0].s;
        game.course=i<600?(i&1):2;
        game.mode=i%9<5?i%9:RACING;
        game.steer=game.cars[0].x*.19f;
        game.elapsed=i*13;
        game.countdown=i%300;
        game.rate=i%7?0:448;
        game.impact=i%2;
        game.battery_warning=i%4==0;
        for (unsigned profile=0;profile<3;profile++) {
            run=(struct result){0};
            unsigned route=profile==0?RACE:profile==1?RACE_192:RACE_120;
            // Exercise the interactive selector and explicit benchmark paths.
            // READY now displays the selected resolution. Hold that label
            // constant so pixel parity compares the same scene.
            run.path=(i/4)%2 && game.mode!=READY?RACE:route;
            game.detail=run.path==RACE?profile:0;
            run.budget.level=(i/7)%3;
            overlap=(i/2)%2;
            assert(present() && !draining && written==76800 && !run.stalls);
            if (!profile) {
                memcpy(original[0],pixels,sizeof pixels);
                continue;
            }
            unsigned expected=game.mode!=RACING?241:profile==1?204:147;
            assert(run.packets==expected+GPU_UPLOADS);
            for (unsigned y=0;y<240;) {
                unsigned n=race_rows(route,game.mode,y);
                assert(n<=2 && y+n<=240 && (n==1 || (y>=24 && y<212)));
                for (unsigned j=0;j<n;j++)
                    assert(!memcmp(original[0]+y*320,pixels+(y+j)*320,640));
                y+=n;
            }
        }
    }
    puts("PASS 900 race poses at three row densities, native instrumentation and simulated DMA");
}

// Exercise the real readback path, including the texture preamble,
// row order, final drain and all eight camera angles of the cube.
static void capture_sweep(void)
{
    static struct graphics model;
    static struct output want;
    snapshot=true;
    for (unsigned id=0;id<CASES;id++) {
        memset(&run,0,sizeof run);
        if (id<24) {
            run.path=RACE_CHECK;
            run.pattern=id;
            race_init(&game);
            race_preset(&game,id);
            game.guide=id&1;
        } else if (id<32) {
            run.path=ISLAND_CHECK;
            run.pattern=id-24;
            voxel_begin(world(),1);
            island_preset(world(),run.pattern);
        } else {
            run.path=CUBE_CHECK;
            run.pattern=id-32;
        }
        rows=0;
        assert(!fixture(&model,id,&want));
        // Fixture.user points to the fixture's expired stack copy.
        if (model.scene.composite) {
            model.scene.user=&game;
            for (unsigned y=0;y<240;y++) model.scene.composite(&model.scene,want.pixels[y],y);
        }
        assert(present() && rows==240 && !memcmp(pixels,want.pixels,sizeof pixels));
    }
    snapshot=false;
    puts("PASS all 40 readbacks, 9600 USB rows match reference fixtures");
}

// Reject a corrupt response after any packet, including the final palette
// update whose ACK travels in the first drawing transaction.
static void resource_sweep(void)
{
    race_init(&game);
    run=(struct result){.path=RACE};
    assert(present() && run.uploads==GPU_UPLOADS);
    run.frames++;
    assert(present() && run.uploads==GPU_UPLOADS);
    game.cars[0].s=161;
    assert(present() && run.uploads==GPU_UPLOADS+4 && resident_verge);
    assert(present() && run.uploads==GPU_UPLOADS+4);
    game.cars[0].s=321;
    assert(present() && run.uploads==GPU_UPLOADS+8 && !resident_verge);
    for (unsigned i=0;i<GPU_UPLOADS;i++) {
        game.course^=1;
        inject_row=i+1==GPU_UPLOADS?0:255-GPU_UPLOADS+i;
        inject=0x1000;
        assert(!present() && run.error==(inject_row?25u:20u) && !resident_pack);
        assert(!draining);
        remaining=0; // release the aborted transaction
        inject=run.error=0;
        memset(atlas,0,sizeof atlas);
        unsigned n=run.uploads;
        assert(present() && run.uploads==n+GPU_UPLOADS);
        run.frames++;
        assert(present() && run.uploads==n+GPU_UPLOADS);
    }
    inject_row=7;
    puts("PASS all 18 interrupted pack uploads and cache recovery");
}

int main(void)
{
#ifdef GPU_INDEX_TEST
    index_enabled=true;
#endif
    resource_sweep();
    capture_sweep();
    race_sweep();
    for (unsigned q=0;q<3;q++) {
        overlap=false;
        unsigned base=route(ISLAND,q);
        assert(base==500*241);
        for (int i=0;i<2;i++) {
            overlap=i;
            unsigned fast=route(ISLAND_FAST,q);
            assert(fast<base*3/4);
            printf("PASS q%u overlap %u: packets %u -> %u in 500 island frames\n",q,i,base,fast);
        }
    }
    run.path=RACE_CHECK;
    race_init(&game);
    assert(present());
    run.path=CUBE_CHECK;
    assert(present());
    inject=0x1000;
    assert(!present() && run.error==20);
}
