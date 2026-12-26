#pragma once
#include <stdint.h>
#include <stdbool.h>

enum { ALS_WINDOW=16, ALS_SEARCH_STEPS=80 };

// Feed a continuous complex 400 Hz stream with erasures in their original slots.
typedef struct {
    int year,month,day,hour,minute,second,summer;
} als_date;
typedef struct {
    als_date date;
    float offset,quality;
    unsigned aligned,verified,estimated,carrier,frames,good;
    uint32_t updated, evidence[3];
    uint8_t confidence[3]; /* minute, hour, date. 0 absent, 1 tentative, 2 verified */
    unsigned window,usable,rejected,parity_errors,unstable;
    float margin[2],peak,runner;
    int drift;
} als_status;
typedef struct {float i,q;} als_iq;
typedef struct {float best,second; int value;} als_rank;
typedef struct {
    als_rank group[12],times,plain,date;
    float sum[23];
    unsigned step,count;
    bool profile;
} als_search;
typedef struct {
    /* The completed ring survives re-acquisition. Only out.window rows
     * are consecutive evidence. The current write slot is never exported. */
    als_status out;
    float soft[ALS_WINDOW][60];
    uint32_t boundary[ALS_WINDOW],segment[ALS_WINDOW];
    unsigned frame,run,ranked,profiles;
    /* Everything from search onwards is expendable on carrier loss. */
    als_search search;
    float scores[4800],phase[160];
    als_iq history[640],sum,lo,step,acc;
    als_iq pulse[400];
    uint8_t missing[160];
    unsigned count,fill,tick,erased,epoch,offset,stable,prev,valid;
    als_date last;
    float power;
    unsigned lost, last_second;
    bool marker_gap;
} als_clock;
bool als_profile(als_clock *a);
void als_reacquire(als_clock *a);
unsigned als_stored(const als_clock *a);
void als_finish(als_clock *a,uint32_t ms);
void als_init(als_clock *a);
void als_feed(als_clock *a,float i,float q,bool gap,uint32_t ms);
bool als_frame(const float *bits,als_date *out);
bool clock_calendar(int y,int mo,int d,int w);
void als_advance(als_date *d,unsigned seconds);
