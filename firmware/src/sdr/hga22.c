// Parallel HGA22 receiver. The 135.6 kHz channel is at -26.4 kHz in
// the existing 100 kIQ/s stream. No retuning or host time is required.
#include "hga22.h"
#include "hot.h"
#include <stddef.h>
#include <math.h>
#include <string.h>

// Even parity, start low and stop high, least significant data bit first.
static unsigned word(unsigned b)
{
    return (b<<1) | (__builtin_parity(b)<<9) | 1024;
}

void hga_gap(hga_clock *h)
{
    // Do not rebuild reference waveforms or touch the last good date
    // on a lost bank. Wait for 1760 new samples before reading the ring.
    h->lo=(als_iq){1,0};
    h->acc=(als_iq){0,0};
    h->floor=h->best=0;
    h->div=h->pos=h->peak=h->wait=h->count=h->prior=0;
}

void hga_init(hga_clock *h)
{
    hga_gap(h);
    // 200 baud, 8E1, lower tone = mark. References for fixed bytes.
    static const uint8_t header[]={0x68,10,0,0x16};
    for(int k=0;k<4;k++) {
        float a=0;
        for(int j=0;j<110;j++) {
            float step=(word(header[k])>>(j/10))&1 ? -.53407075f:.53407075f;
            float mid=a+step*.5f;
            h->ref[k][j]=(als_iq){cosf(mid),sinf(mid)};
            a+=step;
        }
    }
}

static SDR_HOT als_iq dot(const hga_clock *h,unsigned pos,const als_iq *ref,int n,int sign)
{
    float i=0,q=0;
    for(int j=0;j<n;j++) {
        const int16_t *p=h->ring[(pos+j)&2047];
        float a=ref[j].i,b=ref[j].q*sign;
        i+=a*p[0]+b*p[1];
        q+=a*p[1]-b*p[0];
    }
    return (als_iq){i,q};
}
static float mag(als_iq x) {return sqrtf(x.i*x.i+x.q*x.q);}

// Three consecutive telegrams. The checksum never contributes to ranking.
static unsigned pick(const hga_clock *h,unsigned offset,unsigned n,unsigned a,unsigned b)
{
    unsigned best=0,index=0;
    const uint8_t *p=(const uint8_t *)&h->frame[0]+offset;
    const uint8_t *q=(const uint8_t *)&h->frame[1]+offset;
    const uint8_t *r=(const uint8_t *)&h->frame[2]+offset;
    for(unsigned j=0;j<n;j++) {
        unsigned score=p[j]+q[(j+a)%n]+r[(j+b)%n];
        if(score>best) {best=score;index=j;}
    }
    return index;
}
#define PICK(field,a,b) pick(h,offsetof(hga_frame,field),sizeof(h->frame[0].field),a,b)
static void resolve(hga_clock *h,hga_result *out,uint32_t now)
{
    unsigned seq=PICK(seq,1,2),s=PICK(sec,10,20);
    unsigned m=PICK(min,(s+10)/60,(s+20)/60);
    unsigned t=m*60+s;
    unsigned hour=PICK(hour,(t+10)/3600,(t+20)/3600);
    unsigned d=PICK(day,0,0),mo=PICK(month,0,0)+1,y=PICK(year,0,0);
    if(!clock_calendar(y,mo,d&31,d>>5)) return;
    als_date date={2000+y,mo,d&31,hour%24,m,s,hour/24};
    unsigned ok=0;
    for(int j=0;j<3;j++) {
        if(j) als_advance(&date,10);
        unsigned sum=16*(seq+j)+7+4*date.second+date.minute+date.hour+
                     128*date.summer+d+mo+y;
        ok+=(uint8_t)sum==h->frame[j].sum;
    }
    if(ok>=2 && date.day==(int)(d&31)) {
        out->date=date;
        out->updated=now;
        out->accepted++;
    }
}

// Matched complex tone integrals per bit. Rotate each by the phase
// accumulated since the byte start, preserving phase across bit edges.
static SDR_HOT void scores(hga_clock *h,unsigned pos,uint8_t *dest,unsigned n,unsigned which)
{
    als_iq z[11][2];
    for(int k=0;k<11;k++)
        for(int b=0;b<2;b++) z[k][b]=dot(h,pos+10*k,h->ref[0],10,b?-1:1);
    float best=0;
    unsigned winner=0;
    for(unsigned j=0;j<n;j++) {
        unsigned value=j;
        if(which==4) value=j*16+7;
        if(which==8) value=j*4;
        if(which==10 && j>=24) value=j-24+128;
        if(which==12) value=j+1;
        unsigned bits=word(value);
        float i=0,q=0;
        for(int k=10;k>=0;k--) {
            unsigned b=(bits>>k)&1;
            float a=b?-.809016994f:.809016994f;
            float x=.587785252f*i-a*q+z[k][b].i;
            q=.587785252f*q+a*i+z[k][b].q;
            i=x;
        }
        float v=sqrtf(i*i+q*q);
        if(v>best) {best=v;winner=j;}
        if(which!=14) dest[j]=(uint8_t)fminf(255,v*900/h->best);
    }
    if(which==14) *dest=winner;
}

// End-of-telegram detector at 2 kHz. Correlate only the framing,
// broadcast address, zero fraction and terminator. Keep the best
// alignment until no stronger peak arrives for 92 ms, then score one
// byte per tick. 1760 + 200 samples fit the 2048-sample circular buffer.
static void sample(hga_clock *h,hga_result *out,uint32_t now)
{
    unsigned pos=++h->pos;
    if(pos<1760) return;
    unsigned start=pos-1760;
    if(h->count && start-h->prior>20400) h->count=0;
    static const uint8_t index[]={0,1,1,0,2,2,2,3},offset[]={0,1,2,3,5,6,7,15};
    float total=0;
    for(unsigned k=0;k<8;k++)
        total+=mag(dot(h,start+110*offset[k],h->ref[index[k]],110,1));
    if(pos==1760) h->floor=total;
    h->floor+=(total-h->floor)*.002f;
    if(!h->wait && total>h->floor*2.35f) h->wait=200;
    if(!h->wait) return;
    if(h->wait>16 && total>h->best) {h->best=total;h->peak=start;h->wait=200;}
    if(--h->wait>=16) return;
    unsigned k=15-h->wait;
    if(k==0) {
        unsigned spacing=h->peak-h->prior;
        if(spacing<19950 || spacing>20050) h->count=0;
        h->prior=h->peak;
        if(h->count==3) {
            memmove(h->frame,h->frame+1,2*sizeof(hga_frame));
            h->count--;
        }
    }
    hga_frame *f=&h->frame[h->count];
    unsigned at=h->peak+110*k;
    switch(k) {
#define FIELD(i,name) case i: scores(h,at,f->name,sizeof f->name,k); break
    FIELD(4,seq); FIELD(8,sec); FIELD(9,min); FIELD(10,hour);
    FIELD(11,day); FIELD(12,month); FIELD(13,year);
#undef FIELD
    case 14: scores(h,at,&f->sum,256,k);break;
    case 15:
        out->bursts++;
        if(++h->count==3) resolve(h,out,now-(start-h->peak)/2);
        h->best=0;
    }
}

void hga_feed(hga_clock *h,hga_result *out,int i,int q,uint32_t now)
{
    // Rotate by +26399.17 Hz, including the measured ~6 ppm clock
    // offset. Integrate 50 samples and renormalize every half ms.
    float a=h->lo.i,b=h->lo.q;
    h->acc.i+=a*i-b*q;
    h->acc.q+=b*i+a*q;
    h->lo=(als_iq){-.08779925f*a-.99613819f*b,.99613819f*a-.08779925f*b};
    if(++h->div<50) return;
    h->div=0;
    float scale=1.5f-.5f*(h->lo.i*h->lo.i+h->lo.q*h->lo.q);
    h->lo.i*=scale; h->lo.q*=scale;
    int16_t *p=h->ring[h->pos&2047];
    p[0]=fmaxf(-32768,fminf(32767,h->acc.i));
    p[1]=fmaxf(-32768,fminf(32767,h->acc.q));
    h->acc=(als_iq){0,0};
    sample(h,out,now);
}
