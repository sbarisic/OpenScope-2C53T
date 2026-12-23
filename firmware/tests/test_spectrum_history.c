#include "spectrum_history.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static peak_history_t p;
static wf_clock_t w;
static wf_pixels_t rows;
static float bins[FFT_BINS];

static void burst(void)
{
    float v=0;
    for (unsigned i=0;i<FFT_BINS;i++) bins[i]=-100;
    bins[5]=-4;
    bins[2047]=-10;
    peak_add(&p,5,bins,1,2047);
    bins[5]=-30;
    peak_add(&p,205,bins,1,2047);
    assert(peak_at(&p,250,0,&v)==8 && v==-4);
    assert(peak_at(&p,250,319,&v)==10 && v==-10);
    assert(peak_at(&p,1001,0,&v)==2 && v==-30);
    assert(!peak_at(&p,1200,0,&v));
    memset(&p,0,sizeof p);
    peak_add(&p,UINT32_MAX-120,bins,1,60);
    assert(peak_at(&p,30,0,&v)>0);
    assert(!peak_at(&p,1100,0,&v));
}

static void intervals(void)
{
    w.span=1000;
    wf_advance(&w,0,true,true);
    assert(wf_add(&w,rows,bins,1,2047,0,100));
    bins[5]=-6;
    assert(wf_add(&w,rows,bins,1,2047,0,100));
    bins[5]=-70;
    assert(!wf_add(&w,rows,bins,1,2047,0,100));
    assert(w.maximum[0]==-6 && rows[0][0]==15);
    wf_advance(&w,36,true,false);
    assert(w.row[0].kind==WF_DATA && w.row[1].kind==WF_GAP &&
           w.row[2].kind==WF_UNKNOWN);
    wf_advance(&w,0,false,false);
    assert(w.events==2);
    const unsigned span[]={1000,2000,5000,10000};
    for (unsigned s=0;s<4;s++) {
        w=(wf_clock_t){.span=span[s]};
        for (unsigned ms=0;ms<4*w.span;ms++) wf_advance(&w,1,true,true);
        assert(w.base==224 && !w.remainder && w.events==224);
        assert(w.group==1 && w.count==56 && w.head==0);
    }
    w=(wf_clock_t){.span=1000};
    for (unsigned i=0;i<100;i++) wf_advance(&w,34,true,true);
    assert(w.group==2 && w.base==190);
    wf_advance(&w,75,true,true);
    assert(w.group==2);
    for (unsigned i=0;i<500;i++) wf_advance(&w,10,true,true);
    assert(w.group==1);
    for (unsigned i=0;i<90;i++) wf_advance(&w,100,true,true);
    assert(w.group==8);
}
int main(void)
{
    burst();
    intervals();
    puts("PASS spectrum history, zoom endpoints, peak expiry, all spans, gaps and hysteresis");
}
