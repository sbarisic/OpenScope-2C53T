/* Display-owned. The tail has one interpretation per view. */
#pragma once
#include "shared_mem.h"
#include <stdbool.h>
#include <stdint.h>

enum { SPEC_W=SHMEM_FFT_WATERFALL_COLS, WF_N=SHMEM_FFT_WATERFALL_ROWS, PEAK_N=10 };
typedef struct {
    float db[PEAK_N][SPEC_W];
    uint32_t epoch[PEAK_N];
    uint16_t valid;
} peak_history_t;
typedef struct {
    uint32_t end;                 /* exclusive, in 1/56 of the selected span */
    float reference;
    uint8_t height, kind;
} wf_interval_t;
enum { WF_EMPTY, WF_GAP, WF_UNKNOWN, WF_DATA };
/* Only pixels live in the tail. Row timing and maxima use the live scratch. */
typedef struct {
    float maximum[SPEC_W];
    wf_interval_t row[WF_N];
    uint32_t base, remainder, window, events, gaps, unknown;
    unsigned samples, span;
    uint8_t head, count, group, candidate;
    bool started,uncertain;
} wf_clock_t;
typedef uint8_t wf_pixels_t[WF_N][SPEC_W];

void spectrum_max(float *dst,const float *db,unsigned lo,unsigned hi,bool reset);
void peak_add(peak_history_t *p,uint32_t ms,const float *db,unsigned lo,unsigned hi);
unsigned peak_at(const peak_history_t *p,uint32_t ms,unsigned x,float *level);
void wf_advance(wf_clock_t *w,uint32_t dt,bool acquired,bool analyzed);
bool wf_add(wf_clock_t *w,wf_pixels_t pixels,const float *db,unsigned lo,unsigned hi,
            float reference,float range);
