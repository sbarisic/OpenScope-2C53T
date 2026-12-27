/* GEN uses normalized time and level. The compiler and renderer are portable
 * so that host tests can check the same samples the timer will consume. */
#include "awg.h"
#include <string.h>
#include <limits.h>

void aw_default(aw_program *p)
{
    memset(p,0,sizeof *p);
    p->step[0]=(aw_step){.mhz=1000000,.length=20,.vpp=2000,.mid=1650,.duty=50};
    p->count=1; p->interval_ms=1000; p->level=128; p->idle_mv=500;
}

uint32_t aw_rate(const aw_program *p)
{
    return 250000u << (p->rate<=3 ? p->rate : 0);
}

static uint16_t code_mv(unsigned mv) { return (mv*4095u+1650u)/3300u; }

const char *aw_compile(aw_program *p,unsigned *bad)
{
    *bad=0;
    if (!p->count || p->count>AW_STEPS || p->mode>AW_SEQUENCE ||
        p->repeat>1 || p->source>AW_PERIOD || p->policy>AW_QUEUE ||
        p->idle>AW_LAST || p->idle_mv>3300 || p->channel>1 || p->falling>1 ||
        p->level<3 || p->level>252 || !p->interval_ms || p->interval_ms>3600000 ||
        p->rate>3) return "Invalid program";
#ifndef AWG_LAB
    if (p->rate>2) return "Lab rate disabled";
#endif
    if (p->policy==AW_QUEUE && (p->mode==AW_CONT || (p->mode==AW_SEQUENCE && p->repeat)))
        return "Queue needs a finite run";
    for (unsigned j=0;j<AW_SHAPES;j++) {
        const aw_shape *a=&p->shape[j];
        if (!a->n) continue;
        if (a->n<2 || a->n>AW_POINTS || a->p[0].x || a->p[a->n-1].x!=65535)
            return "Invalid endpoints";
        for (unsigned k=0;k<a->n;k++) {
            const aw_point *q=&a->p[k];
            if (q->y>4095 || q->kind>AW_CURVE || q->bend < -100 || q->bend>100 ||
                (k && q->x<=a->p[k-1].x)) return "Invalid point";
        }
    }
    const uint32_t den=aw_rate(p)*1000u;
    for (unsigned i=0;i<p->count;i++) {
        *bad=i;
        aw_step *s=&p->step[i];
        if (s->wave>=AW_CUSTOM+AW_SHAPES || !s->length || s->length>3600000 ||
            s->timed>1 || s->delay_ms>3600000 || !s->duty || s->duty>99 ||
            s->phase>=360) return "Invalid step";
        if (!s->mhz || s->mhz>den/2) return "Need 2 samples per cycle";
        if (2u*s->mid<s->vpp || 2u*s->mid+s->vpp>6600u) return "Offset / Vpp exceed rails";
        s->low=((2u*s->mid-s->vpp)*4095+3300)/6600;
        s->span=((2u*s->mid+s->vpp)*4095+3300)/6600-s->low;
        uint64_t num=(uint64_t)s->mhz<<32;
        s->inc=num/den; s->rem=num%den;
        s->warnings=(s->mhz>den/32 ? AW_COARSE : 0) | (p->rate>2?AW_FAST:0);
        uint32_t duty=((uint64_t)s->duty<<32)/100;
        /* Samples use truncated phase. At an integral ten ticks/cycle
         * tick 1 is floor(2^32/10), so rounding this limit UP would
         * silently turn a one-tick pulse into two. */
        uint32_t min=s->inc, max=0u-min-(s->rem!=0);
        s->threshold=duty<min?min:(duty>max?max:duty);
        if ((s->wave==1 || s->wave==6) && (duty!=s->threshold ||
            ((uint64_t)den*s->duty)%(100ull*s->mhz))) s->warnings|=AW_DUTY;
        if (s->wave>=AW_CUSTOM) {
            const aw_shape *a=&p->shape[s->wave-AW_CUSTOM];
            if (!a->n) return "Missing custom shape";
            for (unsigned k=1;k<a->n;k++)
                if ((uint64_t)(a->p[k].x-a->p[k-1].x)*den < 65535ull*s->mhz)
                    s->warnings|=AW_DETAIL;
        }
        /* At small integer periods a shape can alias entirely to DC. */
        if (den%s->mhz==0 && den/s->mhz<=256 && s->wave!=7 && s->span) {
            uint32_t phase=((uint64_t)s->phase<<32)/360;
            uint16_t first=aw_code(p,i,phase,0);
            unsigned k=1,n=den/s->mhz;
            for (;k<n;k++) if (aw_code(p,i,phase+((uint64_t)k<<32)/n,0)!=first) break;
            if (k==n) return "All samples identical";
        }
    }
    return NULL;
}

static const uint16_t quarter[257]={

    0,25,50,75,100,126,151,176,201,226,251,276,301,326,351,376,
    401,426,451,476,501,526,551,576,601,626,651,675,700,725,750,774,
    799,824,848,873,897,922,946,971,995,1019,1044,1068,1092,1116,1141,1165,
    1189,1213,1237,1261,1285,1308,1332,1356,1380,1403,1427,1450,1474,1497,1521,1544,
    1567,1590,1613,1636,1659,1682,1705,1728,1751,1774,1796,1819,1841,1864,1886,1908,
    1930,1952,1975,1997,2018,2040,2062,2084,2105,2127,2148,2170,2191,2212,2233,2254,
    2275,2296,2317,2337,2358,2378,2399,2419,2439,2460,2480,2500,2519,2539,2559,2578,
    2598,2617,2636,2656,2675,2694,2713,2731,2750,2769,2787,2805,2824,2842,2860,2878,
    2896,2913,2931,2948,2966,2983,3000,3017,3034,3051,3068,3084,3101,3117,3133,3149,
    3165,3181,3197,3213,3228,3244,3259,3274,3289,3304,3319,3333,3348,3362,3377,3391,
    3405,3419,3433,3446,3460,3473,3486,3499,3512,3525,3538,3551,3563,3575,3588,3600,
    3611,3623,3635,3646,3658,3669,3680,3691,3702,3713,3723,3733,3744,3754,3764,3774,
    3783,3793,3802,3811,3821,3830,3838,3847,3856,3864,3872,3880,3888,3896,3904,3911,
    3919,3926,3933,3940,3947,3953,3960,3966,3972,3978,3984,3990,3996,4001,4006,4011,
    4016,4021,4026,4030,4035,4039,4043,4047,4051,4054,4058,4061,4064,4067,4070,4073,
    4075,4078,4080,4082,4084,4086,4087,4089,4090,4091,4092,4093,4094,4094,4095,4095,
    4095,
};
static unsigned sine(uint32_t phase)
{
    unsigned x=(phase>>20)&2047;
    if (x>1024) x=2048-x;
    if (x==1024) return 4095;
    unsigned i=x>>2, f=x&3;
    unsigned y=(quarter[i]*(4-f)+quarter[i+1]*f+2)>>2;
    return y;
}

static unsigned piece(const aw_shape *a,uint32_t x)
{
    unsigned l=0,h=a->n-1;
    while (h-l>1) {
        unsigned m=(l+h)>>1;
        if (a->p[m].x<=x) l=m; else h=m;
    }
    const aw_point *b=&a->p[l],*e=&a->p[h];
    if (x==e->x) return e->y;
    if (b->kind==AW_HOLD || x==b->x) return b->y;
    if (b->kind==AW_STEP) return e->y;
    int t=((x-b->x)<<15)/(e->x-b->x);
    if (b->kind==AW_CURVE) t+=(((32768-t)*t)>>15)*b->bend/100;
    return (b->y*(32768-t)+e->y*t+16384)>>15;
}

uint16_t aw_code(const aw_program *p,unsigned i,uint32_t phase,uint32_t noise)
{
    const aw_step *s=&p->step[i];
    unsigned v;
    switch(s->wave) {
    case 0: v=(4095+((phase>>31)?-1:1)*(int)sine(phase)+1)/2; break;
    case 1: case 6: v=phase<s->threshold?4095:0; break;
    case 2: v=((phase>>31)?~phase:phase)>>19; break;
    case 3: v=phase>>20; break;
    case 4: v=sine(phase>>1); break; /* one rectified lobe per requested period */
    case 5: v=phase>>31?0:sine(phase); break;
    case 7: v=noise>>20; break;
    default: v=piece(&p->shape[s->wave-AW_CUSTOM],phase>>16);
    }
    return s->low+(s->span*v+2047)/4095;
}

static void enter(const aw_program *p,aw_cursor *c,unsigned i)
{
    const aw_step *s=&p->step[i];
    c->index=i; c->phase=0; c->error=0; c->rng=0x456789ab;
    c->delay=(uint64_t)s->delay_ms*(aw_rate(p)/1000);
    c->timed=p->mode==AW_SEQUENCE && s->timed;
    c->left=c->timed?(uint64_t)s->length*(aw_rate(p)/1000):
        (p->mode==AW_SINGLE?1:s->length);
}
static uint32_t random_next(uint32_t x)
{
    x^=x<<13; x^=x>>17; return x^(x<<5);
}
static uint32_t start(const aw_step *s) { return ((uint64_t)s->phase<<32)/360; }

void aw_begin(const aw_program *p,aw_cursor *c)
{
    *c=(aw_cursor){.infinite=p->mode==AW_CONT,.denominator=aw_rate(p)*1000};
    enter(p,c,0);
    if (p->idle==AW_VALUE) c->idle=code_mv(p->idle_mv);
    if (p->idle==AW_FIRST) c->idle=aw_code(p,0,start(p->step),random_next(c->rng));
    if (p->idle==AW_LAST) {
        unsigned i=p->mode==AW_SEQUENCE?p->count-1:0;
        const aw_step *s=&p->step[i];
        uint64_t end=p->mode==AW_SEQUENCE && s->timed?
            ((uint64_t)s->length*(aw_rate(p)/1000)-1)*s->mhz:
            ((uint64_t)(p->mode==AW_SINGLE || p->mode==AW_CONT?1:s->length)*c->denominator-1)
            /s->mhz*s->mhz;
        c->idle=aw_code(p,i,start(s)+((end%c->denominator)<<32)/c->denominator,random_next(c->rng));
    }
}

/* Bresenham carry on the word remainder. Exactly Fs ticks advance by f
 * turns for integer Hz, without accumulating a rounding error per cycle.
 * The phase offset does not move the cycle counter's wrap boundary. */
void aw_fill(const aw_program *p,aw_cursor *c,uint16_t *out,unsigned n)
{
    const aw_step *s=&p->step[c->index];
    uint32_t offset=start(s);
    while (n--) {
        if (c->done || c->delay) {
            if (c->delay) --c->delay;
            *out++=c->idle;
            continue;
        }
        c->rng=random_next(c->rng);
        uint16_t code=aw_code(p,c->index,c->phase+offset,c->rng);
        *out++=code;
        uint32_t old=c->phase;
        c->error+=s->rem;
        c->phase+=s->inc;
        if (c->error>=c->denominator) { c->error-=c->denominator; c->phase++; }
        if (!c->infinite && (c->timed || c->phase<old) && !--c->left) {
            if (p->idle==AW_LAST) c->idle=code;
            unsigned next=c->index+1;
            if (p->mode!=AW_SEQUENCE || (next>=p->count && !p->repeat)) c->done=1;
            else {
                enter(p,c,next==p->count?0:next);
                s=&p->step[c->index]; offset=start(s);
            }
        }
    }
}

unsigned aw_table(const aw_program *p)
{
    const aw_step *s=p->step;
    uint32_t den=aw_rate(p)*1000u;
    if (p->mode!=AW_CONT || s->wave==7 || s->delay_ms || !s->mhz) return 0;
    /* The table may contain several complete cycles. Require both the
     * phase and fractional carry to repeat at its wrap boundary. */
    uint32_t a=den, b=s->mhz;
    while (b) { uint32_t r=a%b; a=b; b=r; }
    unsigned n=den/a;
    return n<=256?n:0;
}

const char *aw_validate(aw_program *p,unsigned *bad)
{
    const char *why=aw_compile(p,bad);
    if (why) return why;
    /* GEN loopback: a 128-sample sine refill can exceed 53k cycles.
     * Reserve 25% of the deadline and use circular DMA above 250 kS/s. */
    if (p->rate && !aw_table(p)) {
        *bad=0;
        return "Use 250 kS/s for DDS";
    }
    return NULL;
}

int aw_custom(aw_program *p,unsigned i)
{
    unsigned used=0;
    for (unsigned j=0;j<p->count;j++) if (j!=i && p->step[j].wave>=AW_CUSTOM)
        used|=1u<<(p->step[j].wave-AW_CUSTOM);
    unsigned old=p->step[i].wave;
    if (old>=AW_CUSTOM && !(used&(1u<<(old-AW_CUSTOM)))) return old-AW_CUSTOM;
    for (int j=0;j<AW_SHAPES;j++) if (!(used&(1u<<j))) {
        if (old>=AW_CUSTOM) p->shape[j]=p->shape[old-AW_CUSTOM];
        else p->shape[j]=(aw_shape){.p={{0,0,0,0},{32768,4095,0,0},{65535,0,0,0}},.n=3};
        p->step[i].wave=AW_CUSTOM+j;
        return j;
    }
    return -1;
}

void aw_remove(aw_program *p,unsigned i)
{
    if (p->count<=1 || i>=p->count) return;
    --p->count;
    memmove(p->step+i,p->step+i+1,(p->count-i)*sizeof(aw_step));
}
