#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ch1_pair.h"
#include "scope_freq.h"

static uint8_t a[1024],b[1024],out[2048];

static void tone(double hz)
{
    double w=2*M_PI*hz/125e6;
    for (unsigned i=0;i<1024;i++) {
        a[i]=lround(110+50*sin(i*w));
        b[i]=lround(102+51.1225*sin((i+0.455)*w));
    }
    a[0]=255; b[0]=0;
    ch1_pair_build(out,a,b);
    double err=0;
    for (unsigned i=5;i<1020;i++) {
        assert(out[2*i]==a[i]);
        double e=out[2*i+1]-(110+50*sin((i+0.5)*w));
        err+=e*e;
    }
    assert(err/1015<0.5);
    bool fast=ch1_pair_fast(a);
    assert(fast==(hz>=5e6));
    scope_freq_t r;
    assert(scope_freq_estimate(fast?out+512:a,1024,fast?250e6:125e6,&r));
    assert(fabs(r.hz-hz)<15000);
}

int main(void)
{
    for (unsigned mask=0;mask<=3;mask++)
        for (unsigned rate=0;rate<=0x14;rate++)
            assert(ch1_pair_eligible(mask,rate,true,false,false)==(mask==1 && rate<=4));
    assert(!ch1_pair_eligible(1,4,false,false,false));
    assert(!ch1_pair_eligible(1,4,true,true,false));
    assert(!ch1_pair_eligible(1,4,true,false,true));
    memset(a,110,sizeof a);
    memset(b,102,sizeof b);
    a[0]=0; b[0]=255;
    ch1_pair_build(out,a,b);
    assert(!ch1_pair_fast(a));
    for (unsigned i=0;i<sizeof out;i++) assert(out[i]==110);
    tone(1e6); tone(5e6); tone(20e6); tone(32e6); tone(40e6);
    /* Same vector as FastCh1MatchesFirmware in the Windows reader. */
    for (unsigned i=0;i<1023;i++) {
        a[i+1]=(i*37+13)%224;
        b[i+1]=(i*73+19)%228;
    }
    ch1_pair_build(out,a,b);
    uint32_t hash=2166136261u;
    for (unsigned i=2;i<2048;i++) hash=(hash^out[i])*16777619u;
    assert(hash==0x768c4e09u);
    puts("PASS paired CH1 timing and correction");
}
