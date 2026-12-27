#include "probe_comp.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    probe_fit_t fit;
    uint8_t x[PROBE_POINTS];
    assert(probe_measure(NULL,&fit)==PROBE_MISSING);
    memset(x,128,sizeof x);
    assert(probe_measure(x,&fit)==PROBE_MISSING);
    for (int phase=0;phase<250;phase++) {
        for (int shape=-1;shape<=1;shape++) {
            for (int i=0;i<PROBE_POINTS;i++) {
                int pos=(i+phase)%250,t=pos%125;
                int e=t<20?shape*(20-t):0;
                x[i]=(pos<125?200+e:116-e)+i%3-1;
            }
            assert(probe_measure(x,&fit)==(shape<0?PROBE_LOW:shape>0?PROBE_HIGH:PROBE_FLAT));
            assert(fit.edge>=25 && fit.edge<=274 && (fit.edge+phase)%250==0);
            assert(fit.low==116 && fit.high==200);
        }
    }
    for (int i=0;i<PROBE_POINTS;i++) x[i]=i%125<62?130:210;
    assert(probe_measure(x,&fit)==PROBE_UNSTABLE);
    x[32]=227;
    assert(probe_measure(x,&fit)==PROBE_CLIP);
    /* One extra count in each seven-sample window at 80 counts p-p. */
    for (int d=-1;d<=1;d++) {
        for (int i=0;i<PROBE_POINTS;i++)
            x[i]=(i%250<125?200:120)+(i%250==4?d:0);
        assert(probe_measure(x,&fit)==PROBE_FLAT);
        assert(fit.error_bp==d*18);
    }
    puts("probe compensation: 750 phase/shape cases + fault checks passed");
}
