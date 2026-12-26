#include "receiver.h"
#include <math.h>
#include "hot.h"

uint32_t radio_gap(uint32_t tag,uint32_t expected) {return (tag-expected)&0x7fffff;}
unsigned survey_freq(unsigned index) {return ((uint64_t)index*RF_LIMIT)/65536;}
void survey_add(peak *bins,unsigned hz,unsigned level) {
    if(hz>=RF_LIMIT) return;
    unsigned ix=((uint64_t)hz<<16)/RF_LIMIT;
    if(level>bins[ix>>4].level) bins[ix>>4]=(peak){ix,level};
}
unsigned survey_snap(const peak *bins,unsigned hz,unsigned span) {
    unsigned best=0,result=hz;
    for(unsigned i=0;i<SURVEY_N;i++) {
        unsigned f=survey_freq(bins[i].bin);
        unsigned delta=f>hz?f-hz:hz-f;
        if(delta<=span/64 && bins[i].level>best && bins[i].level>12) {
            best=bins[i].level; result=f;
        }
    }
    return result;
}
// Low-pass both quadratures before envelope detection. DC rejection
// and a bounded peak follower precede conversion to TMR6's 8 kHz cadence.
SDR_HOT int demod(detector *d,radio_iq x,unsigned filter,unsigned volume,int16_t *pcm)
{
    static const float alpha[]={.18f,.28f,.38f};
    float a=alpha[filter%3],i=x.i,q=x.q;
    for(int n=0;n<3;n++) {
        d->i[n]+=a*(i-d->i[n]); d->q[n]+=a*(q-d->q[n]);
        i=d->i[n]; q=d->q[n];
    }
    float mag=sqrtf(i*i+q*q);
    d->env+=.001f*(mag-d->env);
    float v=mag-d->env;
    d->gain+=(fabsf(v)>d->gain?.03f:.0001f)*(fabsf(v)-d->gain);
    d->y[0]+=.16f*(v-d->y[0]);
    d->y[1]+=.16f*(d->y[0]-d->y[1]);
    d->acc+=8000;
    if(d->acc<IQ_RATE) return 0;
    d->acc-=IQ_RATE;
    float y=d->y[1]*volume*10/(1+d->gain);
    *pcm=(int16_t)fmaxf(-120,fminf(120,y));
    return 1;
}
