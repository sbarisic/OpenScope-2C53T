#include <assert.h>
#include <stdio.h>
#include "meter_filter.h"
int main(void)
{
    meter_series_t s = {0};
#define SAMPLE(n,t,x) meter_observe(&s,n,t,0,"V",0,0,3,true,x)
    assert(SAMPLE(UINT32_MAX,0,1)==1);
    assert(SAMPLE(0,40,1.001f)==1);
    assert(SAMPLE(1,100,1.002f)>1);
    assert(SAMPLE(2,120,-3)==-3);
    assert(SAMPLE(4,160,-3.001f)==-3.001f);
    assert(SAMPLE(5,4010,-3)==-3);
    assert(meter_observe(&s,6,4030,0,"mV",1,1,3,true,-3.001f)==-3.001f);
    meter_observe(&s,7,4031,0,"mV",1,1,3,false,0);
    assert(!s.filter.valid);
    puts("PASS meter jitter, ramp, step, wrap, gap, range, invalid");
}
