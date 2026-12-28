#pragma once
#include "raster.h"
enum { GO=1,BRAKE=2,LEFT=4,RIGHT=8,PAUSE=16,BACK=32,RESET_CAR=64, GUIDE=512, TRIAL=2048 };
enum { READY,COUNTDOWN,RACING,PAUSED,FINISHED };
enum { TRACK=1480, LAPS=3, STEP=100 };
typedef struct {
    float x,v,s,lateral;
    unsigned checkpoint,stuck;
} car;
// Passage times at 2 m intervals and lateral offsets in sixteenths of
// a metre. Store the two best laps and a scratch lap in volatile RAM.
enum { MARKS=TRACK/2+1 };
typedef struct {
    uint16_t at[MARKS];
    int8_t x[MARKS];
} ghost_lap;
typedef struct {
    ghost_lap best[2],live;
    unsigned next;
} ghost_bank;
typedef struct {
    car cars[4];
    ghost_bank *ghosts;
    bool trial;
    uint8_t detail; // 0 native, 1 four of five, 2 half of the scene rows
    unsigned mode,position,elapsed,lap_start,best,lap,record;
    unsigned countdown,impact,skid,wall_hits,contacts,passes,recoveries,lock,quality;
    unsigned course,other_record,rate;
    // Camera, wheel load and particles are visual only. Integrate on the
    // same 100 Hz tick as physics, independent of presentation cadence.
    float steer,follow,pitch,load;
    unsigned model,showcase,finish_view;
    uint8_t lod[4];
    bool braking;
    struct { float x,s; unsigned age; } rubber[16];
    struct { float x,s; unsigned age,kind; } spray[24];
    unsigned marks,drops;
    bool battery_warning,guide;
} race;
void race_init(race *r);
void race_tick(race *r,unsigned keys,unsigned pressed);
void race_scene(scene *s,race *r,unsigned frame);
unsigned race_pilot(const race *r);
