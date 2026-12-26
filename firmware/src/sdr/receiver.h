#pragma once
#include "als162.h"

enum { IQ_RATE=100000, SPECTRUM_N=2048, SURVEY_N=4096, RF_LIMIT=6250000, BLOCK_N=127 };
typedef struct {int16_t i,q;} radio_iq;
typedef struct {uint32_t tag; radio_iq data[BLOCK_N];} radio_block;
_Static_assert(sizeof(radio_block)==512,"SPI bank");
bool radio_configure(unsigned range);
bool radio_tune(unsigned hz,unsigned generation,unsigned mode);
bool radio_read(radio_block *block);

typedef struct {uint16_t bin,level;} peak;
typedef struct {
    float fft[4096],window[2048];
    uint8_t rows[56][320];
    unsigned row;
} plot_data;
typedef struct {
    union {
        struct {als_clock clock; als_iq recent[1600]; uint8_t flags[1600];};
        struct {plot_data plot; peak survey[SURVEY_N];};
    };
    uint8_t snapshot[19200];
    radio_block banks[32];
    int16_t pcm[1024];
} radio_storage;
typedef struct {
    float i[3],q[3],env,gain,y[2];
    unsigned acc;
} detector;
int demod(detector *d,radio_iq x,unsigned filter,unsigned volume,int16_t *pcm);
unsigned survey_snap(const peak *bins,unsigned hz,unsigned span);
unsigned survey_freq(unsigned index);
void survey_add(peak *bins,unsigned hz,unsigned level);
uint32_t radio_gap(uint32_t tag,uint32_t expected);
