#pragma once
#include "als162.h"

typedef struct {
    uint8_t seq[16],sec[60],min[60],hour[48],day[256],month[12],year[100],sum;
} hga_frame;
typedef struct {
    als_date date;
    uint32_t updated;
    unsigned bursts,accepted;
} hga_result;
typedef struct {
    hga_frame frame[3];
    int16_t ring[2048][2];
    als_iq ref[4][110];
    als_iq lo,acc;
    float floor,best;
    unsigned div,pos,peak,wait,count,prior;
} hga_clock;

void hga_init(hga_clock *h);
void hga_gap(hga_clock *h);
void hga_feed(hga_clock *h,hga_result *out,int i,int q,uint32_t now);
