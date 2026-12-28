#pragma once
#include "raster.h"
#ifdef GPU_MANAGED
#define GPU_RALLY 1
#endif
enum { GO=1,BRAKE=2,LEFT=4,RIGHT=8,PAUSE=16,BACK=32,RESET_CAR=64, GUIDE=512, TRIAL=2048 };
enum { READY,COUNTDOWN,RACING,PAUSED,FINISHED };
#ifdef GPU_RALLY
enum { COURSES=3, TRACK=3000, LAPS=1, STEP=100, HANDBRAKE=4096, CAM=8192, NOTES=16384 };
typedef struct {
    float omega,normal,slip,angle,travel;
    unsigned surface;
} tyre;
typedef struct {
    float x,z,y,yaw,rate,u,v,vy,ax,ay,rpm,gas,pedal,rack,bank,tilt;
    int gear,shift,reverse;
    tyre wheel[4];
    unsigned air,landings,damage;
} vehicle_state;
#else
enum { COURSES=3, TRACK=1480, LAPS=3, STEP=100 };
#endif
typedef struct {
    float x,v,s,lateral;
    unsigned checkpoint,stuck;
} car;
// Passage times at 2 m intervals and lateral offsets in sixteenths of
// a metre. Store the two best laps and a scratch lap in volatile RAM.
#ifdef GPU_RALLY
enum { MARKS=TRACK/8+2 };
typedef struct {
    uint32_t at[MARKS];
#else
enum { MARKS=TRACK/2+1 };
typedef struct {
    uint16_t at[MARKS];
#endif
    int8_t x[MARKS];
} ghost_lap;
typedef struct {
    ghost_lap best[COURSES],live;
    unsigned next;
#ifdef GPU_RALLY
    unsigned model[COURSES],times[COURSES][3],splits[COURSES][3][3];
#endif
} ghost_bank;
typedef struct {
    car cars[4];
    ghost_bank *ghosts;
    bool trial;
    uint8_t detail; // 0 native, 1 four of five, 2 half of the scene rows
    unsigned mode,position,elapsed,lap_start,best,lap,record;
    unsigned countdown,impact,skid,wall_hits,contacts,passes,recoveries,lock,quality;
    unsigned course,records[COURSES],rate;
    unsigned filmed,playhead,angle;
    bool replay;
    // Camera, wheel load and particles are visual only. Integrate on the
    // same 100 Hz tick as physics, independent of presentation cadence.
    float steer,follow,pitch,load;
    unsigned model,showcase,finish_view;
    uint8_t lod[4];
    bool braking;
    struct { float x,s; unsigned age; } rubber[16];
    struct { float x,s; unsigned age,kind; } spray[24];
    unsigned marks,drops;
#ifdef GPU_RALLY
    vehicle_state car;
    int segment,split,delta;
    unsigned soil,flare;
    unsigned kind,camera,manual,abs_on,tc,penalty,finish_ms,event_ms,service;
    unsigned note,cue,split_age,sequence,gate,repairs,launch,stage_ms[3];
    unsigned markers[3],broken_sign;
    float camera_yaw,grip,track_yaw,width,camber,local_y;
    bool direct,missed,ghost_visible,sound_off,drift;
    float rear_spin;
    int slip_degrees;
    unsigned slide_ticks;
#endif
    bool battery_warning,guide;
} race;
#ifdef GPU_RALLY
void rally_inspect(race *r,unsigned metres);
#endif
void race_init(race *r);
void race_tick(race *r,unsigned keys,unsigned pressed);
void race_scene(scene *s,race *r,unsigned frame);
unsigned race_pilot(const race *r);
