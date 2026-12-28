#include "race.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static ghost_bank session;
static race r;
static scene view;
static uint16_t surface[240][320],tex[TEX_WORDS];
static unsigned peak,visible;

static void picture(const char *file)
{
    packet line;
    race_scene(&view,&r,r.elapsed);
    unsigned blends=0;
    for (unsigned i=0;i<view.num;i++) blends+=!!(view.tris[i].style&GPU_BLEND);
    visible+=blends!=0;
    for (int i=0;i<240;i++) {
        encode_line(&view,&line,i);
        assert(!view.skipped && reference(&line,surface[i],tex));
    }
    if (view.peak>peak) peak=view.peak;
    if (file) {
        FILE *out=fopen(file,"wb");
        assert(out && fwrite(surface,sizeof surface,1,out)==1);
        fclose(out);
    }
}

static void drive(void)
{
    race_tick(&r,0,PAUSE);
    assert(r.mode==COUNTDOWN);
    for (unsigned i=0;i<12000 && r.mode!=FINISHED;i++) {
        race_tick(&r,race_pilot(&r),0);
        if (i%10==0) picture(NULL);
        assert(!r.contacts && !r.passes);
    }
    assert(r.mode==FINISHED && r.best && r.record==99);
}

int main(int argc,char **argv)
{
    (void)argv;
    race_init(&r);
    r.ghosts=&session;
    r.record=99;for (unsigned i=0;i<COURSES;i++) r.records[i]=99;
    race_tick(&r,0,TRIAL);
    assert(r.trial && r.mode==READY);
    picture(argc>1?"trialmenu.raw":NULL);
    for (unsigned course=0;course<COURSES;course++) {
        assert(r.course==course && !session.best[course].at[MARKS-1]);
        drive();
        ghost_lap best=session.best[course];
        assert(best.at[MARKS-1]==r.best);
        for (int j=1;j<MARKS;j++) {
            assert(best.at[j]>best.at[j-1] && best.x[j]>=-94 && best.x[j]<=94);
        }
        printf("Course %u best %u, %u ticks\n",course,r.best,r.elapsed);
        picture(argc>1 && !course?"trialend.raw":NULL);
        race_tick(&r,0,PAUSE);
        for (unsigned i=0;i<316;i++) race_tick(&r,0,0);
        assert(r.mode==RACING && !r.cars[0].s);
        unsigned previous=visible;
        picture(argc>1 && !course?"ghost.raw":NULL);
        assert(visible>previous);
        race_tick(&r,0,PAUSE);
        ghost_lap live=session.live;
        for (unsigned n=0;n<21;n++) race_tick(&r,GO,0);
        assert(!memcmp(&live,&session.live,sizeof live));
        race_tick(&r,0,PAUSE);
        // Wait beyond the maximum storable lap time. Preserve prior record.
        r.elapsed=65535;
        for (unsigned i=0;i<5000 && r.lap==1;i++) race_tick(&r,race_pilot(&r),0);
        assert(r.lap==2 && !memcmp(&best,&session.best[course],sizeof best));
        // Complete the race and switch without polluting arcade records.
        for (unsigned i=0;i<8000 && r.mode!=FINISHED;i++) race_tick(&r,race_pilot(&r),0);
        assert(r.mode==FINISHED && r.record==99);
        race_tick(&r,0,RIGHT);
        assert(r.trial && r.mode==READY && r.ghosts==&session);
    }
    race_tick(&r,0,TRIAL);
    assert(!r.trial && r.record==99 && r.mode==READY);
    printf("PASS time trials, per-course ghost, pause and timeout, peak %u, bank %zu bytes\n",
           peak,sizeof session);
}
