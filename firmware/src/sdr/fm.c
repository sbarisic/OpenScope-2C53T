// Wideband FM for the CH1 receiver. Frequencies are nominal dial settings.
// A real 12.5 MS/s ADC cannot distinguish stations with the same folded IF.
#include "receiver.h"
#include "hot.h"
#include <math.h>
#include <string.h>
#include <stddef.h>

unsigned fm_alias(unsigned khz)
{
    unsigned v=khz%12500;
    return (v>6250?12500-v:v)*1000;
}

void fm_reset(fm_state *f)
{
    // Do not regenerate the oscillator on a discontinuity. A long
    // restart can overflow the 31-bank ring again before it drains.
    memset(f,0,offsetof(fm_state,osc));
}

void fm_init(fm_state *f)
{
    fm_reset(f);
    // 19 kHz and 57 kHz repeat after 250 samples. One shared table in
    // display scratch avoids trigonometry and oscillator drift in the ISR path.
    for(unsigned n=0;n<250;n++) {
        float a=6.28318530718f*n/250;
        f->osc[n]=(als_iq){cosf(a),sinf(a)};
    }
}

// RDS block check, polynomial x^10 + x^8 + x^7 + x^5 + x^4 + x^3 + 1.
// Demand the exact A, B and D offsets. Block C/C' carries no PS characters.
static SDR_HOT unsigned syndrome(unsigned x)
{
    x &= 0x3ffffff;
    for(int j=15;j>=0;j--) if(x&(1024u<<j)) x^=0x5b9u<<j;
    return x;
}

static void bit(fm_state *f,fm_lane *r,unsigned b)
{
    // Four rolling 26-bit windows, MSB first. Test once per symbol phase.
    unsigned *w=r->word;
    for(unsigned j=0;j<3;j++) w[j]=w[j]*2+((w[j+1]>>25)&1);
    w[3]=w[3]*2+b;
    if(syndrome(w[0])!=0xfc || syndrome(w[1])!=0x198) return;
    unsigned pi=(w[0]>>10)&65535,group=(w[1]>>10)&65535;
    if(!pi) return;
    // Eight timing hypotheses can agree on one group. Only independent
    // transmissions can confirm an identifier or a two-character segment.
    if(f->ticks-f->last_pi>=700) {
        f->last_pi=f->ticks;
        if(f->candidate==pi && f->pi!=pi) {
            f->pi=pi; f->seen=f->confirmed=0;
        }
        f->candidate=pi;
        f->groups++;
    }
    if(f->pi!=pi || group>>12 || syndrome(w[3])!=0x1b4 ||
       f->ticks-f->last_ps<700) return;
    f->last_ps=f->ticks;
    unsigned ix=group&3,mask=1u<<ix;
    char *s=f->ps+2*ix;
    unsigned a=(w[3]>>18)&255,c=(w[3]>>10)&255;
    if(a<32 || a>126 || c<32 || c>126) return;
    if((f->seen&mask) && s[0]==(char)a && s[1]==(char)c) f->confirmed|=mask;
    else f->confirmed&=~mask;
    s[0]=a; s[1]=c; f->seen|=mask;
}

// 9500 = 8 * 1187.5. Integrate over each eighth-bit, correlate the two
// opposite halves of a biphase symbol, then compare adjacent phasors.
// Differential detection rejects constant phase and tolerates a slow drift.
static SDR_HOT void rds(fm_state *f)
{
    unsigned k=f->ticks++&7;
    fm_lane *lane=&f->lane[k];
    lane->v=f->mix;
    f->mix=(als_iq){0,0};
    float x=0,y=0;
    for(unsigned n=0;n<8;n++) {
        als_iq v=f->lane[(k-n)&7].v;
        x+=n<4?v.i:-v.i; y+=n<4?v.q:-v.q;
    }
    bit(f,lane,x*lane->prev.i+y*lane->prev.q<0);
    lane->prev=(als_iq){x,y};
    if(f->ticks-f->last_pi>95000) f->pi=f->candidate=f->confirmed=f->seen=0;
    if(f->ticks-f->last_ps>190000) f->confirmed=f->seen=0;
}

// atan on the smaller/larger ratio. Error below 0.002 rad over a quadrant.
// A fade to zero contributes no phase step instead of a wrap impulse.
static inline float angle(float x,float y)
{
    float a=fabsf(x),b=fabsf(y);
    float t=a>b ? b/(a+1e-12f) : a/(b+1e-12f);
    float v=t*(.78539816f-(t-1)*(.2447f+.0663f*t));
    if(b>a) v=1.57079633f-v;
    if(x<0) v=3.14159265f-v;
    return y<0?-v:v;
}

SDR_HOT bool fm_sample(fm_state *f,radio_iq z,unsigned volume,int16_t *pcm)
{
    float i=z.i,q=z.q;
    float v=angle(i*f->i+q*f->q,q*f->i-i*f->q);
    f->i=i; f->q=q;
    als_iq p=f->osc[f->phase],r=f->osc[(3*f->phase)%250];
    f->phase=(f->phase+19)%250;
    f->mix.i+=v*r.i; f->mix.q+=v*r.q;
    if((f->chip+=19)>=500) {f->chip-=500; rds(f);}
    f->pilot.i+=v*p.i; f->pilot.q+=v*p.q;
    f->power+=i*i+q*q;
    if(++f->n==5000) {
        // A 20 ms coherent window. At 250 kIQ/s a 6.75 kHz pilot
        // deviation gives about 170 milliradians. Check phase continuity
        // as well as amplitude to reject wide noise while searching.
        float x=f->pilot.i*.0004f,y=f->pilot.q*.0004f;
        float mag=x*x+y*y;
        f->level=sqrtf(f->power/5000);
        f->mr=sqrtf(mag)*1000;
        float dot=x*f->prior.i+y*f->prior.q;
        if(mag>.0025f && mag<.09f && dot>.002f &&
           dot*dot>.75f*mag*(f->prior.i*f->prior.i+f->prior.q*f->prior.q)) {
            if(f->quality<8) f->quality++;
        } else if(f->quality) f->quality--;
        f->prior=(als_iq){x,y}; f->pilot=(als_iq){0,0};
        f->power=0; f->n=0; f->windows++;
    }
    // European 50 us de-emphasis. Three cascaded length-five moving
    // averages before decimation suppress folding of the stereo and RDS
    // subcarriers. The PC rejects the pilot and resamples to its audio clock.
    f->de+=.07688365f*(v-f->de);
    // Evaluate the symmetric convolution only at emitted samples.
    float *d=f->z;
    d[8+f->div]=f->de;
    if(++f->div<5) return false;
    f->div=0;
    v=((d[0]+d[12])+3*(d[1]+d[11])+6*(d[2]+d[10])+10*(d[3]+d[9])+
       15*(d[4]+d[8])+18*(d[5]+d[7])+19*d[6])*.008f;
    for(unsigned j=0;j<8;j++) d[j]=d[j+5];
    f->dc+=.005f*(v-f->dc);
    v=(v-f->dc)*volume*1800;
    *pcm=(int16_t)(v>32767?32767:v< -32768?-32768:v);
    return true;
}
