#pragma once
#include <math.h>

// Angles are bounded by the courses, animation loop and island seed.
// Reduce to the nearest quadrant with a split pi/2. Fused subtraction
// retains the low bits of the phase even at the largest terrain angle.
// These helpers are private to the renderer and movement code.
static inline float gpu_wave(float angle,unsigned cosine)
{
    float turns=angle*0.63661977237f;
    int n=(int)(turns+copysignf(.5f,turns));
    float r=fmaf(-(float)n,1.570796370506286621f,angle);
    r=fmaf((float)n,4.371138828673793e-8f,r);
    float z=r*r;
    unsigned q=(unsigned)n+cosine;
    // Taylor expansions on [-0.79,0.79], with room at quadrant boundaries.
    float p;
    if (q&1)
        p=1+z*(-.5f+z*(1.f/24+z*(-1.f/720+z*(1.f/40320-z/3628800))));
    else
        p=r+r*z*(-1.f/6+z*(1.f/120+z*(-1.f/5040+z/362880)));
    return (q&2)?-p:p;
}

static inline float gpu_sin(float t) { return gpu_wave(t,0); }
static inline float gpu_cos(float t) { return gpu_wave(t,1); }
