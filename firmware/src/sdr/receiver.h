#pragma once
#include "hga22.h"

enum { IQ_RATE=100000, SPECTRUM_N=2048, SURVEY_N=4096, RF_LIMIT=6250000, BLOCK_N=127 };
typedef struct {int16_t i,q;} radio_iq;
typedef struct {uint32_t tag; radio_iq data[BLOCK_N];} radio_block;
_Static_assert(sizeof(radio_block)==512,"SPI bank");
bool radio_configure(unsigned range);
bool radio_tune(unsigned hz,unsigned generation,unsigned mode);
bool radio_read(radio_block *block);

enum { FM_RATE=250000, FM_AUDIO=50000, FM_CHUNK=2500, FM_RING=8192, FM_MODE=5, FM_MIN=87500, FM_MAX=108000 };
typedef struct {als_iq v,prev; unsigned word[4];} fm_lane;
typedef struct {
    als_iq mix,pilot,prior;
    fm_lane lane[8];
    float i,q,power,de,dc,z[13];
    unsigned phase,chip,ticks,n,quality,mr,level,windows,div;
    unsigned last_pi,last_ps,groups,candidate,pi,seen,confirmed;
    char ps[9];
    als_iq osc[250];
} fm_state;
unsigned fm_alias(unsigned khz);
void fm_init(fm_state *f);
void fm_reset(fm_state *f);
bool fm_sample(fm_state *f,radio_iq z,unsigned volume,int16_t *pcm);
bool radio_wide(void);

typedef struct {uint16_t bin,level;} peak;
typedef struct {
    float fft[4096],window[2048];
    uint8_t rows[56][320];
    unsigned row;
} plot_data;
typedef struct {
    union {
        // FM reuses the inactive plot and clock arena. Keep the 32 common
        // banks in place so other views never depend on the FM layout.
        struct {fm_state fm; int16_t audio[FM_RING]; radio_block extra[64];};
        struct {als_clock clock; hga_clock hga; als_iq recent[1600]; uint8_t flags[1600];};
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
