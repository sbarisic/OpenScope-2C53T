#pragma once
#include "raster.h"
#include "race.h"

enum { STRAFE_L=128, STRAFE_R=256, DIG=GUIDE, PLACE=1024, NEW_ISLAND=TRIAL };
enum { MAP=48, SHARDS=5, VIEW_W=160, VIEW_H=120, HORIZON_Y=51 };
typedef struct {
    uint8_t height[MAP][MAP],material[MAP][MAP];
    uint16_t color[VIEW_H][VIEW_W],sky[(HORIZON_Y+1)/2];
    uint8_t ripple[VIEW_H];
    uint16_t ocean[3];
    float x,z,y,vy,yaw;
    unsigned found,ticks,seed,blocks,animation,quality,record;
    uint8_t goal[SHARDS][2],west[MAP],east[MAP];
    char clock[12],record_time[12],number[8];
    bool paused,done,battery_warning,builder;
    uint8_t notice,notice_ticks;
    unsigned next_column,rate;
    float sn,co;
    uint16_t (*display)[VIEW_W],(*draw)[VIEW_W];
    int target_x,target_z;
} island;
void voxel_begin(island *v,unsigned seed);
void voxel_tick(island *v,unsigned keys,unsigned press);
void voxel_prepare(scene *s,island *v,bool pipeline);
unsigned voxel_rows(const island *v,unsigned y);
void voxel_column(island *v);
void voxel_scene(scene *s,island *v);
unsigned voxel_pilot(const island *v);
