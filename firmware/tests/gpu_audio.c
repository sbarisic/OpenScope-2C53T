#include "engine.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    for (enum cue c=HOP;c<=COMPLETE_ISLE;c++) {
        engine_cue(c);
        unsigned energy=0,first=0,last=0;
        while (!engine_finished()) {
            int v=engine_sample();
            if (engine_samples()==1) first=v;
            last=v;
            assert(v>0 && v<255 && engine_samples()<=512);
            energy+=(v-128)*(v-128);
        }
        assert(first==128 && last==128 && energy>10000);
        for (unsigned i=0;i<100;i++) assert(engine_sample()==128);
        assert(!engine_underruns() && !engine_clips());
        printf("PASS cue %d, %u samples, energy %u\n",c,engine_samples(),energy);
    }
    race r={0};
    engine_reset();
    assert(engine_sample()==128 && engine_underruns()==1);
    engine_reset();
    unsigned low=255,high=0,count=0;
    for (unsigned frame=0;frame<10000;frame++) {
        r.mode=frame<90?COUNTDOWN:RACING;
        r.countdown=frame<90?300-frame*3:0;
        r.cars[0].v=(frame%591)*.1f;
        r.impact=frame%23;
        r.skid=frame%9;
        engine_fill(&r);
        unsigned elapsed=133+(frame*13)%268;
        for (unsigned i=0;i<elapsed;i++) {
            unsigned sample=engine_sample();
            if (sample<low) low=sample;
            if (sample>high) high=sample;
        }
        count+=elapsed;
    }
    assert(engine_samples()==count && !engine_underruns() && !engine_clips());
    assert(low>0 && low<85 && high>170 && high<255);
    printf("PASS engine effects: %u samples [%u,%u], no clips or underruns\n",count,low,high);
    for (int i=0;i<600;i++) engine_sample();
    assert(engine_underruns()>0);
    engine_fill(&r);
    count=engine_underruns();
    for (int i=0;i<400;i++) engine_sample();
    assert(engine_underruns()==count);
}
