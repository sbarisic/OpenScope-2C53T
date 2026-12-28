#include "phase.h"
#include <assert.h>
#include <stdio.h>
#include <stdint.h>

static double worst;
static unsigned count;
static void check(float x)
{
    double s=gpu_sin(x), c=gpu_cos(x);
    double e=fmax(fabs(s-sin(x)),fabs(c-cos(x)));
    assert(e<2e-7 && fabs(s*s+c*c-1)<4e-7);
    if (e>worst) worst=e;
    count++;
}

int main(void)
{
    uint32_t state=42;
    for (int i=0;i<1000000;i++) {
        state=state*1664525u+1013904223u;
        check((int32_t)state/2048.f);
        check((int32_t)state/8388608.f);
        check((int32_t)state/536870912.f);
    }
    for (int i=-1;i<=667562;i++) {
        float a=(float)(i*1.5707963267948966);
        check(a);
        check(nextafterf(a,INFINITY));
        check(nextafterf(a,-INFINITY));
    }
    for (int i=0;i<51941;i++) check(.03f*i);
    printf("PASS %u angle pairs, maximum component error %.9g\n",count,worst);
}
