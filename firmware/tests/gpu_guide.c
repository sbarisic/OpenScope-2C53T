// Inspect the scene-local pace note alongside the real simulation.
#include "../src/gpu/race.c"
#include <assert.h>

static race r;
static scene view;
static uint16_t rgb[HEIGHT][WIDTH],tile[TEX_WORDS];

static void frame(const char *file)
{
    packet p;
    race_scene(&view,&r,0);
    for (int y=0;y<HEIGHT;y++) {
        encode_line(&view,&p,y);
        assert(!view.skipped && reference(&p,rgb[y],tile));
    }
    if (file) {
        FILE *f=fopen(file,"wb");
        assert(f && fwrite(rgb,sizeof rgb,1,f)==1);
        fclose(f);
    }
}

int main(int argc,char **argv)
{
    race_init(&r);
    race_tick(&r,0,GUIDE);
    race_tick(&r,0,PAUSE);
    assert(r.mode==COUNTDOWN && r.guide);
    r.mode=RACING;
    r.cars[0].s=320;
    r.cars[0].v=25;
    frame(argc>1?argv[1]:NULL);
    assert(road.direction==-1 && !road.brake);
    r.cars[0].s=1094;
    r.cars[0].v=59;
    frame(argc>2?argv[2]:NULL);
    assert(road.direction==1 && road.brake);
    race_tick(&r,0,PAUSE);
    frame(argc>3?argv[3]:NULL);
    assert(r.mode==PAUSED);
    race_tick(&r,0,GUIDE);
    assert(!r.guide && r.mode==PAUSED);
    unsigned alerts=0;
    for (unsigned course=0;course<COURSES;course++) {
        race_init(&r);
        r.course=course;
        race manual=r;
        for (unsigned t=0;t<10000 && r.mode!=FINISHED;t++) {
            unsigned keys=race_pilot(&r),start=t==0?PAUSE:0;
            race_tick(&r,keys,start|(t==0?GUIDE:0));
            race_tick(&manual,keys,start);
            assert(r.guide && !manual.guide);
            assert(r.mode==manual.mode && r.elapsed==manual.elapsed &&
                   !memcmp(r.cars,manual.cars,sizeof r.cars));
            pace_note(&r);
            alerts+=road.brake;
            if (!(t%25)) frame(NULL);
        }
        assert(r.mode==FINISHED && r.guide);
    }
    assert(alerts);
    printf("PASS turn guide, all three races unchanged, %u braking ticks\n",alerts);
}
