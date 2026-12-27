#include "fft_compact.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* The M4 assembly loads both swaps together. Reference swaps in each
 * pair must address four distinct complex elements. */
void arm_bitreversal_32(uint32_t *p, uint16_t n, const uint16_t *table)
{
    assert(n%4==0);
    for (unsigned i=0;i<n;i+=4)
        for (unsigned j=i;j<i+2;j++)
            assert(table[j]!=table[i+2] && table[j]!=table[i+3]);
    for (unsigned i=0;i<n;i+=2) {
        unsigned a=table[i]/4,b=table[i+1]/4;
        for (unsigned j=0;j<2;j++) {
            uint32_t t=p[a+j]; p[a+j]=p[b+j]; p[b+j]=t;
        }
    }
}

int main(void)
{
    static float a[4096],b[4096],ref[4096],out[4096];
    arm_rfft_fast_instance_f32 normal,compact;
    assert(arm_rfft_fast_init_f32(&normal,4096)==ARM_MATH_SUCCESS);
    fft_compact_init(&compact,out);
    fft_prepare_cfft(out);
    assert(!memcmp(out,normal.Sint.pTwiddle,sizeof out));
    fft_prepare_split(out);
    assert(!memcmp(out,normal.pTwiddleRFFT,sizeof out));
    static uint8_t seen[256];
    static float expect[4096],got[4096];
    for (unsigned i=0;i<4096;i++) expect[i]=got[i]=i;
    arm_bitreversal_32((uint32_t *)expect,normal.Sint.bitRevLength,normal.Sint.pBitRevTable);
    fft_reorder(got,seen);
    assert(!memcmp(expect,got,sizeof got));
    unsigned seed=1;
    for (unsigned trial=0;trial<64;trial++) {
        for (unsigned i=0;i<4096;i++) {
            seed=1664525u*seed+1013904223u;
            a[i]=b[i]=trial ? (float)(int16_t)(seed>>16) : i==0;
        }
        arm_rfft_fast_f32(&normal,a,ref,0);
        memset(seen,trial,sizeof seen);
        memset(out,trial,sizeof out);
        fft_compact_forward(&compact,b,out,seen);
        assert(!memcmp(ref,out,sizeof out));
    }
    puts("PASS 8192 coefficients, 2048-point permutation and 64 full transforms bit-identical");
}
