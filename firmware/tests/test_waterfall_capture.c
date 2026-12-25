#include "waterfall_capture.h"
#include "fft_live.h"
#include "spectrum_history.h"
#include <assert.h>
#include <stdio.h>

static void feed(wf_chain_t *chain,uint16_t tag,bool publish)
{
    static uint8_t a[1024],b[1024];
    uint8_t raw[512];
    for (unsigned i=0;i<256;i++) {
        raw[2*i]=(uint8_t)(tag*43+i);
        raw[2*i+1]=(uint8_t)~raw[2*i];
    }
    assert(wf_append(chain,tag,raw,a,b,-28)==publish);
    if (!publish) return;
    for (unsigned i=0;i<1024;i++) {
        unsigned x=(uint8_t)((tag-3u+i/256)*43+i);
        assert(a[i]==(x>28?x-28:0));
        assert(b[i]==(x<227?227-x:0));
    }
    int16_t input[1024];
    assert(fft_live_contiguous(a,1024,input,1024)==1024);
    for (unsigned i=1;i<1024;i++)
        assert(input[i]-input[0]==(a[i]-a[0])*FFT_LIVE_GAIN);
}

int main(void)
{
    wf_chain_t chain={0};
    for (unsigned i=0;i<80;i++) feed(&chain,(uint16_t)(65530+i),i>=3);
    /* Both a dropped bank and duplicate start an independent window. */
    for (unsigned i=0;i<6;i++) feed(&chain,75+i,i>=3);
    for (unsigned i=0;i<6;i++) feed(&chain,80+i,i>=3);
    assert(wf_initial_group(5000,2000,WF_HOP)==2);
    assert(wf_initial_group(500,1000,WF_HOP)==32);
    assert(wf_initial_group(12500,2000,WF_HOP)==1);
    wf_clock_t w={.span=2000,.group=2};
    wf_advance(&w,0,true,true);
    wf_interval_t initial=w.row[0];
    for (unsigned i=0;i<2000;i++) {
        assert(wf_row_end(&w,&initial,168)==1+i*168/2000);
        wf_advance(&w,1,false,false);
    }
    assert(w.base==WF_N);
    puts("Waterfall paired continuity, tag wrap, lost hops, FFT input and pixel clock passed");
}
