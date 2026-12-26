// End-to-end test of the second, offset channel inside a 162 kHz IQ stream.
#include "receiver.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static hga_clock h;
static hga_result r;
static unsigned sample_no;
static double phase;
static unsigned noise=42;

static void tone(unsigned bit,unsigned n)
{
    double step=6.283185307179586*(-26400+.83+(bit?-170:170))/IQ_RATE;
    while(n--) {
        phase+=step;
        noise=1664525u*noise+1013904223u;
        int i=150*cos(phase)+500+(int)(noise>>24)-128;
        int q=150*sin(phase)+(int)((noise>>16)&255)-128;
        hga_feed(&h,&r,i,q,sample_no++/100);
    }
}

static void series(unsigned corrupt,unsigned day,bool gap)
{
    hga_init(&h);
    r=(hga_result){0};
    sample_no=0;
    for(unsigned j=0;j<3;j++) {
        tone(1,j?912000:200000);
        if(gap && j==2) hga_gap(&h);
        unsigned sec=42+10*j;
        // Saturday 26 December 2026, 03:49:42 through 03:50:02.
        uint8_t bytes[]={104,10,10,104,((14+j)%16)*16+7,0,0,0,
                         (sec%60)*4,49+sec/60,3,day,12,26,0,22};
        for(int k=4;k<=13;k++) bytes[14]+=bytes[k];
        if(corrupt&(1u<<j)) bytes[14]^=0x5a;
        for(int k=0;k<16;k++) {
            tone(0,500);
            unsigned parity=0;
            for(int b=0;b<8;b++) {
                unsigned bit=(bytes[k]>>b)&1;
                parity^=bit;
                tone(bit,500);
            }
            tone(parity,500);
            tone(1,500);
        }
        assert(!r.accepted);
    }
    tone(1,25000);
}

int main(void)
{
    series(0,218,false);
    assert(r.bursts==3 && r.accepted==1);
    assert(r.date.year==2026 && r.date.month==12 && r.date.day==26);
    assert(r.date.hour==3 && r.date.minute==50 && r.date.second==2 && !r.date.summer);
    assert(r.updated>=22877 && r.updated<=22883);
    hga_init(&h);
    assert(!h.count && r.accepted==1);
    series(1,218,false);
    assert(r.accepted==1);
    series(3,218,false);
    assert(!r.accepted);
    series(0,186,false);
    assert(!r.accepted);
    series(0,218,true);
    assert(!r.accepted);
    puts("PASS HGA22 offset channel, sequence wrap, minute carry, checksums, weekday and gap");
}
