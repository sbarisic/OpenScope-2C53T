#include "ch1_pair.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Synthetic trial. B has both aperture error and a gain/offset mismatch.
 * Fit no parameters from the RF tone being used for validation. */
static void tone(double separation, double mhz)
{
    const double gain=1.025;
    const double pi=acos(-1.0), w=2*pi*mhz/125;
    const double delta=.5-separation;
    pair_filter_t h={.bias=(int32_t)round(-3*PAIR_Q/gain)};
    double coeff[PAIR_TAPS],sum=0;
    for(int j=0;j<PAIR_TAPS;j++) {
        double x=pi*(j-PAIR_RADIUS-delta);
        double window=.54-.46*cos(2*pi*j/(PAIR_TAPS-1));
        sum+=(coeff[j]=window*(x==0?1:sin(x)/x));
    }
    for (int j=0;j<PAIR_TAPS;j++)
        h.tap[j]=(int16_t)round(coeff[j]*PAIR_Q/(sum*gain));
    uint8_t a[PAIR_COUNT],b[PAIR_COUNT],out[2*PAIR_COUNT];
    a[0]=255;
    b[0]=0;
    for(int i=1;i<PAIR_COUNT;i++) {
        a[i]=(uint8_t)round(110+77*sin(w*i));
        b[i]=(uint8_t)round((110+77*sin(w*(i+separation)))*gain+3);
    }
    memset(out,255,sizeof out);
    assert(pair_reconstruct(out,a,b,&h));
    assert(out[2*PAIR_FIRST-1]==255 && out[2*PAIR_END]==255);
    double e=0;
    for(int i=PAIR_FIRST;i<PAIR_END;i++) {
        assert(out[2*i]==a[i]);
        double diff=out[2*i+1]-(110+77*sin(w*(i+.5)));
        e+=diff*diff;
    }
    printf("%.2f samples %.1f MHz RMS %.3f counts\n",separation,mhz,sqrt(e/(PAIR_END-PAIR_FIRST)));
    assert(e/(PAIR_END-PAIR_FIRST)<1);
    h.bias=INT32_MAX;
    assert(!pair_reconstruct(out,a,b,&h));
    h.bias=0;
    a[1]=0;
    assert(!pair_reconstruct(out,a,b,&h));
    a[1]=100;
    b[1023]=227;
    assert(!pair_reconstruct(out,a,b,&h));
}

int main(void)
{
    tone(.5,50);
    tone(.45,10);
    tone(.45,50);
    tone(.55,50);
}
