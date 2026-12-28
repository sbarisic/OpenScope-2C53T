#include "engine.h"
#include <stdatomic.h>

enum { SIZE=512, TARGET=464 };
// The desktop preview owns the entire mixer on its UI thread. Only the
// handheld shares the buffer with an interrupt that must never block.
#ifndef _WIN32
_Static_assert(ATOMIC_INT_LOCK_FREE==2,"timer audio needs atomic word storage");
#endif
static uint8_t pcm[SIZE];
static atomic_uint rd,wr;
static volatile unsigned dry;
static bool finite_cue;
static unsigned limit,osc,engine_step,noise,tire;
static int tail[192];
static unsigned delay_pos;

void engine_reset(void)
{
    dry=limit=osc=engine_step=tire=0;
    wr=0;
    rd=0;
    finite_cue=false;
    noise=0x532c;
    for (unsigned i=0;i<192;i++) tail[i]=0;
    delay_pos=0;
}

unsigned engine_underruns(void) {return dry;}
unsigned engine_clips(void) {return limit;}
unsigned engine_samples(void) {return rd;}

uint8_t engine_sample(void)
{
    unsigned i=atomic_load_explicit(&rd,memory_order_relaxed);
    if (i==atomic_load_explicit(&wr,memory_order_acquire)) {
        if (!finite_cue) dry++;
        return 128;
    }
    uint8_t v=pcm[i&(SIZE-1)];
    atomic_store_explicit(&rd,i+1,memory_order_release);
    return v;
}

static int triangle_wave(unsigned phase)
{
    unsigned v=(phase>>8)&255;
    return (int)(v<128?v:255-v)-64;
}

bool engine_finished(void)
{
    return finite_cue && atomic_load_explicit(&rd,memory_order_acquire)==
                         atomic_load_explicit(&wr,memory_order_acquire);
}

// The board has a single piezo. Keep each sound distinct at 8 kHz,
// fade both ends, and switch off the carrier once the buffer drains.
void engine_cue(enum cue sound)
{
    engine_reset();
    finite_cue=true;
    unsigned n=sound==CHISEL?240:sound==BUILD?304:sound==HOP?360:SIZE;
    for (unsigned i=0;i<n;i++) {
        unsigned attack=i<24?i:24;
        int wave;
        switch (sound) {
        case HOP:
            osc+=2500+12*i;
            wave=triangle_wave(osc)/2;
            break;
        case SHOT:
            noise=noise*1664525u+1013904223u;
            osc+=2600-4*i;
            wave=(int)(noise>>25)-64+triangle_wave(osc)*3/4;
            attack=i<3?i*8:24;
            break;
        case CHISEL:
            noise=noise*1664525u+1013904223u;
            wave=(int)(noise>>25)-64;
            break;
        case BUILD:
            osc+=6400-15*i;
            wave=triangle_wave(osc)+triangle_wave(osc*3)/4;
            break;
        case BEACON:
            osc+=8000+6*i;
            wave=triangle_wave(osc)+triangle_wave(osc*2)/3;
            break;
        case COMPLETE_ISLE:
            osc+=5400+22*i;
            wave=triangle_wave(osc)+triangle_wave(osc*3/2)/3;
            break;
        default: return;
        }
        pcm[i]=(uint8_t)(128+wave*(int)(attack*(n-1-i))/(int)(24*n));
    }
    atomic_store_explicit(&wr,n,memory_order_release);
}

void engine_fill(const race *r)
{
    unsigned head=atomic_load_explicit(&wr,memory_order_relaxed);
    unsigned end=atomic_load_explicit(&rd,memory_order_acquire)+TARGET;
    if (end-head>TARGET) return;
    unsigned velocity=(unsigned)(r->cars[0].v*10);
#ifdef GPU_RALLY
    unsigned rate=(48+(unsigned)r->car.rpm/26)*65536/8000;
#else
    unsigned rate=(92+velocity/3+(velocity%144))*65536/8000;
#endif
    if (!engine_step) engine_step=rate;
    while (head!=end) {
        int value=128;
        if (r->mode==COUNTDOWN && r->countdown%100>=88) {
            osc+=6062;
            value+=triangle_wave(osc)/2;
        } else if (r->mode==RACING) {
            engine_step+=((int)rate-(int)engine_step)/32;
            osc+=engine_step;
            // Uneven combustion pulses, a second harmonic and a gentle
            // shift in pitch as the revs climb through each gear.
            value+=triangle_wave(osc)/4+triangle_wave(osc*2)/6+(osc%65536<7000?7:-1);
            // Surface hiss and the delayed body of the exhaust are mixed
            // in the producer. Timer service stays a single queue pop.
            noise=noise*1664525u+1013904223u;
            value+=((int)(noise>>25)-64)*(int)velocity/6200;
            value+=triangle_wave(osc*3)/12;
            int echo=tail[delay_pos];
            tail[delay_pos]=value-128;
            if (++delay_pos==192) delay_pos=0;
#ifdef GPU_RALLY
            value=128+(value-128)*(7+(int)(r->car.gas*3))/14;
            if(r->car.shift) value=128+(value-128)/2+echo/5;
            if(r->cue) value+=triangle_wave(head*(r->cue>9?8720:11350))/4;
            if(r->car.wheel[0].surface!=1 && !r->car.air)
                value+=((int)(noise>>25)-64)*(int)velocity/3300;
#else
            if (!r->course && r->cars[0].s-r->cars[0].checkpoint/4*TRACK>570 &&
                r->cars[0].s-r->cars[0].checkpoint/4*TRACK<810) value+=echo/3;
#endif
            if (r->impact || r->skid) {
                noise=noise*1664525u+1013904223u;
                int grit=(int)(noise>>24)-128;
                if (r->impact) value+=grit*(int)r->impact/72;
                if (r->skid) {
                    tire+=10600+grit*6;
                    value+=triangle_wave(tire)/3+grit/11;
                }
            }
#ifdef GPU_RALLY
            value=128+(value-128)*3/4;
#endif
        }
        if (value<0 || value>255) {value=value<0?0:255;limit++;}
        pcm[head++&(SIZE-1)]=(uint8_t)value;
    }
    atomic_store_explicit(&wr,head,memory_order_release);
}
