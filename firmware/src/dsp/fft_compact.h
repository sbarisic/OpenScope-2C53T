#pragma once
#include "arm_math.h"
#include "arm_common_tables.h"
#include "fft_quarter.h"

/* The scalar split routine from the pinned CMSIS version reads each
 * coefficient pair before overwriting that pair with its output bin.
 * The real and complex coefficients can therefore share the output
 * buffer. Only for the scalar 4096-point forward transform. */
extern void stage_rfft_f32(const arm_rfft_fast_instance_f32 *,float *,float *);

static inline void fft_compact_init(arm_rfft_fast_instance_f32 *s,float *out)
{
    s->fftLenRFFT=4096;
    s->pTwiddleRFFT=out;
    s->Sint.fftLen=2048;
    s->Sint.pTwiddle=out;
    s->Sint.bitRevLength=0;
    s->Sint.pBitRevTable=NULL;
}

/* Scalar CMSIS uses radix 4 followed by three radix-8 stages for
 * 2048 complex points. Rotate each digit-reversal cycle directly.
 * CMSIS's M4 bit-reversal assembly loads two swaps before writing either,
 * so feeding it a sequential list of overlapping swaps corrupts bins.
 * Only 256 bytes of the eventual magnitude buffer are needed as scratch. */
static inline void fft_reorder(float *in,uint8_t *seen)
{
    enum { points=2048 };
    for (unsigned i=0;i<points/8;i++) seen[i]=0;
    for (unsigned i=0;i<points;i++) {
        if (seen[i>>3] & (1u<<(i&7))) continue;
        float re=in[2*i], im=in[2*i+1];
        unsigned j=i;
        for (;;) {
            seen[j>>3]|=1u<<(j&7);
            unsigned k=((j&3)<<9) | ((j&28)<<4) | ((j&224)>>2) | (j>>8);
            if (k==i) break;
            in[2*j]=in[2*k];
            in[2*j+1]=in[2*k+1];
            j=k;
        }
        in[2*j]=re;
        in[2*j+1]=im;
    }
}

static inline void fft_prepare_cfft(float *out)
{
    for (unsigned i=0;i<512;i++) {
        float s=fft_quarter[2*i], c=fft_quarter[1024-2*i];
        out[2*i]=c;
        out[2*i+1]=s;
        out[1024+2*i]=-s;
        out[1025+2*i]=c;
        out[2048+2*i]=-c;
        out[2049+2*i]=-s;
        out[3072+2*i]=s;
        out[3073+2*i]=-c;
    }
    out[1024]=out[2049]=0.0f;
    out[3072]=-0.0f; /* CMSIS stores negative zero at 3pi/2. */
}

static inline void fft_prepare_split(float *out)
{
    for (unsigned i=0;i<1024;i++) {
        float s=fft_quarter[i], c=fft_quarter[1024-i];
        out[2*i]=s;
        out[2*i+1]=c;
        out[2048+2*i]=c;
        out[2049+2*i]=-s;
    }
    out[2049]=0.0f;
}

static inline void fft_compact_forward(arm_rfft_fast_instance_f32 *s,float *in,
                                       float *out,void *scratch)
{
    fft_prepare_cfft(out);
    arm_cfft_f32(&s->Sint,in,0,0);
    fft_reorder(in,scratch);
    fft_prepare_split(out);
    stage_rfft_f32(s,in,out);
}
