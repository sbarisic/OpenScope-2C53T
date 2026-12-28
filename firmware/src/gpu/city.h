#pragma once
#include "race.h"

enum { CITY_CARS=9, CITY_ROADS=7, CITY_MAX=192, CITY_PROPS=80, CITY_WALKERS=84 };
typedef struct {float x,z,yaw;} cab;
typedef struct {float x,z;int16_t panic,down;int8_t direction;} pedestrian;
typedef struct {int x,y,w,h,depth,type,variant;} landmark;
typedef struct {
    float x,z,yaw,look,speed,step,walk_phase,stance;
    cab cars[CITY_CARS],police;
    int driving,task,heat,caught,escape,clock,notice,flash,cash,hit;
    unsigned ticks,jobs,quality,rate;
    bool paused,battery_warning,map,brake;
    pedestrian people[CITY_WALKERS];
    cab cruiser;
    int health,weapon,rounds[2],reload,cooldown,muzzle,injury,hitmark;
    int stars,officer_hp,retaliate,return_fire,backup;
    int aim_x,aim_y;
    unsigned shots;
    bool deployed,locked,gunshot;
    char ammo[16];
    race motor;
    // Scratch data is owned by the active game in the existing update arena.
    struct {
        int top,bottom,delta,depth;
        const uint16_t *column;
    } wall[320];
    uint16_t facade[6][32][64];
    landmark props[CITY_PROPS];
    int count;
    float eye,cam_x,cam_z,sn,cs;
    char goal[20],balance[12],speedo[12],fps[16];
} city;
void city_begin(city *v);
void city_tick(city *v,unsigned keys,unsigned pressed);
void city_scene(scene *s,city *v);
void city_pair(const scene *s,uint16_t *p,unsigned y);
void city_preset(city *v,unsigned index);
void city_demo(city *v);
void city_column(city *v,int x);

// Shared scanline compositor, implemented alongside the rally mesh and fonts.
void street_player(const city *v,float yaw);
void street_row(uint16_t *pixels,int y);
void street_label(uint16_t *pixels,int x,int y,int size,const char *text,unsigned color);
