#include "voxel.h"
#include <math.h>
#include "phase.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static const int relic[SHARDS][2]={{24,16},{33,24},{26,36},{13,24},{21,7}};

static unsigned hash2(unsigned x,unsigned z,unsigned seed)
{
    unsigned v=(x+seed*3u)*31337u^z*0x85ebca6bu;
    v^=v>>15;
    v*=0x846ca68bu;
    return v^(v>>16);
}

static bool inside(int x,int z) { return x>0 && z>0 && x<MAP-1 && z<MAP-1; }
static int ground(const island *v,int x,int z)
{
    if (!inside(x,z)) return 0;
    int h=v->height[z][x];
    return v->material[z][x]==3?h-3:h;
}

static void shoreline(island *v,int z)
{
    v->west[z]=MAP;
    v->east[z]=0;
    for (int x=0;x<MAP;x++) {
        if (v->height[z][x]<2) continue;
        if (v->west[z]==MAP) v->west[z]=x;
        v->east[z]=x+1;
    }
}

void voxel_begin(island *v,unsigned seed)
{
    memset(v,0,sizeof *v);
    v->seed=seed;
    v->quality=2;
    v->x=24.5f;v->z=8.5f;
    for (int z=1;z<MAP-1;z++) for (int x=1;x<MAP-1;x++) {
        unsigned n=hash2(x,z,seed);
        float dx=x-24,dz=z-24;
        float d=sqrtf(dx*dx+dz*dz);
        float h=4.8f+.9f*gpu_sin(.4f*x)+.85f*gpu_cos(.5f*z+(seed&0xfffff));
        if (d>=16) h+=(16-d)*.75f;
        int y=h<1?0:(int)h;
        if (abs(x-24)<3 && z>=6 && z<=20) y=4;
        if (d>22 && (n&31)==0) y=1;
        v->height[z][x]=y;
        v->material[z][x]=y>1?1:0;
        if (y>2 && n%23==1 && abs(x-24)>3) {
            v->height[z][x]+=2+n%3;
            v->material[z][x]=2;
        }
    }
    // Each beacon has a separate sector. A new seed changes both the
    // terrain and the route. Seed one keeps the recorded benchmark route.
    for (int i=0;i<SHARDS;i++) {
        unsigned n=hash2(i,7,seed);
        int x=relic[i][0],z=relic[i][1];
        if (seed!=1) {
            x+=(int)(n%5)-2;
            z+=(int)((n>>8)%5)-2;
            if (i==SHARDS-1) {x=16+(n>>16)%4;z=10+(n>>19)%4;}
        }
        v->goal[i][0]=x;
        v->goal[i][1]=z;
        // Sit the pillar on the level of a walkable approach. Avoid
        // using a tree as the approach if the other sides are clear.
        int level=4;
        if (seed!=1) {
            unsigned distance=100;
            for (int j=0;j<4;j++) {
                int a=x+(j==0)-(j==1),b=z+(j==2)-(j==3);
                int h=ground(v,a,b);
                unsigned diff=abs(h-4)+(v->material[b][a]==2?10:0);
                if (diff<distance) {distance=diff;level=h;}
            }
        }
        v->height[z][x]=level+3;v->material[z][x]=3;
    }
    for (int z=0;z<MAP;z++) shoreline(v,z);
    snprintf(v->number,sizeof v->number,"%03u",seed%1000);
    v->y=ground(v,24,8);
}

static float wrap(float a)
{
    if (a>3.141593f) a-=6.283186f;
    if (a<-3.141593f) a+=6.283186f;
    return a;
}

unsigned voxel_pilot(const island *v)
{
    if (v->done) return 0;
    for (int i=0;i<SHARDS;i++) {
        float x=v->goal[i][0]+.5f-v->x,z=v->goal[i][1]+.5f-v->z;
        if (v->material[v->goal[i][1]][v->goal[i][0]]!=3) continue;
        float angle=wrap(atan2f(x,z)-v->yaw);
        return (angle>.04f?RIGHT:angle<-.04f?LEFT:0)|(fabsf(angle)<.8f?GO:0);
    }
    return 0;
}

enum { EDGE, PROTECTED, BEDROCK, FULL, EMPTY, MAX_HEIGHT, DUG, PLACED };
static const char *const feedback[]={
    "MAP EDGE","GEM LOCKED","BEDROCK","PACK FULL","DIG FIRST","TOO HIGH","DUG","PLACED"
};

static unsigned edit(island *v,int x,int z,bool dig)
{
    if (!inside(x,z)) return EDGE;
    if (v->material[z][x]==3) return PROTECTED;
    uint8_t *h=&v->height[z][x];
    if (dig) {
        if (!*h) return BEDROCK;
        if (v->blocks>=99) return FULL;
        --*h;
        v->blocks++;
        v->material[z][x]=1;
    } else {
        if (!v->blocks) return EMPTY;
        if (*h>=10) return MAX_HEIGHT;
        ++*h;
        v->blocks--;
        v->material[z][x]=4;
    }
    shoreline(v,z);
    return dig?DUG:PLACED;
}

void voxel_tick(island *v,unsigned keys,unsigned press)
{
    if (press&NEW_ISLAND) {voxel_begin(v,v->seed+1);return;}
    if (v->done && (press&PAUSE)) {
        unsigned best=v->record;
        voxel_begin(v,v->seed);
        v->record=best;
        return;
    }
    if (press&RESET_CAR) v->paused=!v->paused;
    if (v->done) return;
    if (v->paused) {
        if (press&PAUSE) v->builder=!v->builder;
        return;
    }
    if (v->notice_ticks) v->notice_ticks--;
    v->ticks++;
    v->yaw=wrap(v->yaw+(.026f*((!!(keys&RIGHT))-(!!(keys&LEFT)))));
    float sn=gpu_sin(v->yaw),co=gpu_cos(v->yaw);
    float f=.054f*((!!(keys&GO))-(!!(keys&BRAKE)));
    float a=.048f*((!!(keys&STRAFE_R))-(!!(keys&STRAFE_L)));
    float x=v->x+sn*f+co*a,z=v->z+co*f-sn*a;
    int floor=ground(v,v->x,v->z);
    if ((press&PAUSE) && v->y<=floor+.01f) v->vy=.115f;
    v->vy-=.003f;
    v->y+=v->vy;
    if (v->y<floor) { v->vy=0;v->y=floor; }
    if (inside(x,v->z) && ground(v,x,v->z)<=v->y+1.01f) v->x=x;
    if (inside(v->x,z) && ground(v,v->x,z)<=v->y+1.01f) v->z=z;
    if ((press&(DIG|PLACE))==DIG || (press&(DIG|PLACE))==PLACE) {
        v->notice=edit(v,v->x+sn*1.6f,v->z+co*1.6f,(press&DIG)!=0);
        v->notice_ticks=70;
    }
    for (int i=0;i<SHARDS;i++) {
        int cx=v->goal[i][0],cz=v->goal[i][1];
        if (v->material[cz][cx]!=3) continue;
        float dx=v->x-(cx+.5f),dz=v->z-(cz+.5f);
        if (dx*dx+dz*dz<1.6f) {
            v->material[cz][cx]=1;v->height[cz][cx]-=3;
            shoreline(v,cz);
            v->animation=60;
            if (++v->found==SHARDS) {
                v->done=true;
                if (!v->record || v->ticks<v->record) v->record=v->ticks;
            }
        }
    }
    if (v->animation) --v->animation;
}

// RGB565 colors for the three landscape families. Keep the collectible
// and player-built blocks easy to recognise under every sky.
typedef struct {
    uint16_t water,sand,grass,crown,earth,leaves,rim,shade;
    uint16_t sky,dawn,clouds,haze;
} climate;
static const climate themes[]={
    {0x2698,0xff33,0x9768,0x36ec,0x9b2c,0x1bc9,0x45c8,0x2ceb,0x3aff,0xfcd8,0xdeff,0xb4bd},
    {0x1237,0xb75f,0xe7ff,0xcfff,0x5b37,0x1450,0x8edf,0x667f,0x112f,0x4eff,0xd7ff,0x95bd},
    {0x2a97,0xfe26,0xfca9,0xfa6b,0x904a,0xd948,0xfe26,0xea69,0x48cd,0xff2e,0xff4b,0xf3cb}
};

static void cast(island *v,int col,float dx,float dz,float horizon)
{
    int x=v->x,z=v->z,ix=dx<0?-1:1,iz=dz<0?-1:1;
    float sx=1/fmaxf(.00001f,fabsf(dx)),sz=1/fmaxf(.00001f,fabsf(dz));
    float tx=sx*(dx<0?v->x-x:x+1-v->x),tz=sz*(dz<0?v->z-z:z+1-v->z);
    int end=VIEW_H,side=0;
    const climate *t=&themes[(v->seed-1)%3];
    float near=.15f;
    float far_limit=22+8*v->quality;
    for (int step=0;step<58 && end>0 && near<far_limit;step++) {
        float far=tx<tz?tx:tz;
        int h=v->height[z][x],mat=v->material[z][x];
        float dy=(v->y+1.65f-h)*82;
        near=fmaxf(near,.15f);
        int base=horizon+dy/near,top=horizon+dy/fmaxf(far,.15f);
        // A nearer cell may already cover this entire projection. Avoid
        // lighting the hidden cell, but always advance the grid traversal.
        if (end>base || end>top) {
            int fog=32-((int)near&~3);
            if (fog<5) fog=5;
            bool target=x==v->target_x && z==v->target_z && mat!=3;
            if (base<0) base=0;
            if (top<0) top=0;
            if (end>base) {
                unsigned face=mat==3?0xff41:mat==2?t->leaves:mat==4?0xdc05:t->earth;
                unsigned wall=tint(face,0x39b1,side?21:29);
                if (mat==3) wall=(v->ticks/24&1)?0xfce4:0xff41;
                wall=tint(wall,t->haze,fog);
                if (target) wall=tint(wall,v->builder?0x5fff:0xffff,v->builder?19:25);
                int grass=(mat==1 || mat==3)?base+(int)(8/near):0;
                int canopy=mat==2?base+(int)(125/near):0;
                int band=mat==3?base+(int)(21/near):0;
                // Shade the base of cliffs. Cut horizontal light bands
                // into each beacon, aligned to its own block coordinates.
                int foot=end-(int)(15/near);
                int socket=base+(int)(188/near);
                int shaft=base+(int)(45/near);
                unsigned low=tint(wall,0x1069,22);
                if (mat==3 && side) wall=tint(wall,0xee21,18);
                while (end>base) {
                    --end;
                    unsigned color=wall;
                    if (mat==1 && end<grass) color=side?t->shade:t->rim;
                    if (mat==2 && end>canopy) color=side?0x6227:0x82aa;
                    if (mat==3 && end<band) color=end<grass?0xfffd:0xff62;
                    if (v->quality && near<13) {
                        if (mat==3) {
                            if (end>=socket) color=end<socket+(int)(10/near)?0xfffb:0x62b1;
                            else if (end>=band && end<shaft) color=0x9b48;
                        } else if (end>=foot && end>=grass && mat!=2) color=low;
                        if (mat==2 && end<canopy && end<base+(int)(19/near)) color=t->crown;
                    }
                    if (target && end==base) color=0xffff;
                    v->draw[end][col]=color;
                }
            }
            if (end>top) {
                unsigned seed=hash2(x,z,v->seed);
                int shade=(seed&1)?3:0;
                // Low-frequency patches break up the grass on open plains.
                if (mat==1 && v->quality && ((seed>>8)&2))
                    shade+=fog>12?4:0;
                unsigned cap=h==0?t->water:mat==0?t->sand:mat==1?t->grass:mat==2?t->crown:mat==3?0xfffa:0xfd29;
                cap=tint(cap,t->haze,fog-shade);
                // Block-scale sun shadows follow edits and pickups.
                // All traversed cells are inside the map's sentinel rim.
                if (v->quality && h && mat!=3 && near<16) {
                    int rise=v->height[z+1][x]-h;
                    if (v->height[z][x+1]>h || rise>0)
                        cap=tint(cap,0x116c,rise>1?16:23);
                    else if (x+2<MAP && v->height[z][x+2]>h+1)
                        cap=tint(cap,0x216c,24);
                }
                if (target) cap=tint(cap,v->builder?0x5fff:0xffff,v->builder?14:25);
                else if (v->builder && ((x^z)&1)) cap=tint(cap,0x1085,27);
                if (!h && ((v->ticks/22+seed)&3)==0) cap=tint(cap,0x9fff,24);
                while (end>top) {
                    --end;
                    bool edge=end==top || end+1==base;
                    unsigned color=edge && target?0xffff:cap;
                    if (v->builder && !target && edge && near<6) color=tint(cap,0x0846,20);
                    v->draw[end][col]=color;
                }
            }
        }
        if (tx<tz) {x+=ix;near=tx;tx+=sx;side=1;}
        else {z+=iz;near=tz;tz+=sz;side=0;}
        if (!inside(x,z)) break;
    }
    // Below the horizon the open sea has no sky, sun or cloud work.
    int first_water=horizon>0?(int)horizon:0;
    // Reflected sunlight breaks into short horizontal ripples. Use
    // the same phase across a row so runs merge in the span encoder.
    while (end>first_water) {
        --end;
        int depth=end-first_water;
        unsigned wave=v->ripple[end];
        int delta=col-115+(int)(wave&15)-7;
        unsigned sea=v->ocean[depth<3?0:depth<9?1:2];
        if (v->quality && (wave&16) && abs(delta)<4+depth/3)
            sea=(wave&32)?0xfff6:t->clouds;
        v->draw[end][col]=sea;
    }
    int cloud=(col+(int)(v->ticks/35%181))%181;
    int dx2=(col-115)*(col-115);
    while (end>0) {
        --end;
        int d=dx2+(end-30)*(end-30);
        unsigned sky=v->sky[end/2];
        if ((end>=29 && end<33 && cloud>12 && cloud<46) ||
            (end>=26 && end<29 && cloud>21 && cloud<34) ||
            (end>=19 && end<22 && cloud>=67 && cloud<84)) sky=t->clouds;
        if (v->quality && d<340) sky=tint(sky,0xffdb,d<210?16:25);
        v->draw[end][col]=d<140?0xffdb:sky;
    }
}

#include "radar.inc"

// Adjacent rows of the half-height terrain match unless a native
// resolution overlay touches either one. Keep all atlas loads intact.
unsigned voxel_rows(const island *v,unsigned y)
{
    if (y<24 || y>=240 || (y&1)) return 1;
    if (v->done || v->paused) return y>=78 && y<=154 ? 1:2;
    if ((v->animation || v->notice_ticks) && y>=34 && y<=52) return 1;
    if (y>=112 && y<=128) return 1;
    if (y>=178 && y<=232) return 1;
    return 2;
}

static void islands(scene *s,packet *p,int row,int front)
{
    island *v=s->user;
    if (!front) {
        if (row<23) return;
        const uint16_t *line=v->display[row/2];
        for (int x=0;x<VIEW_W;) {
            int r=x+1;
            while (r<VIEW_W && line[x]==line[r]) r++;
            // Coarsen distant runs before command space is exhausted.
            unsigned budget=(v->paused || v->done)?132:row>=179?156:184;
            // Account for the 24 words saved by replacing the full
            // clear with this run. Keep the coarsening threshold fixed.
            if (p->used+24u>=budget && r<x+8) r=x+8;
            bar(s,p,2*x,2*r,0,line[x]);
            x=r;
        }
        return;
    }
    if (row<23) {
        char score[]="0/5";
        score[0]+=v->found;
        if (v->battery_warning) show_low_battery(s,p,row);
        else if (v->rate) show_rate(s,p,5,row,v->rate,v->quality);
        else caption(s,p,8,7,2,row,v->clock,0xffff);
        if (!v->rate && row>=6 && row<=16) {
            int w=5-abs(11-row);
            bar(s,p,96-w,97+w,65535,0x67ff);
        }
        caption(s,p,105,7,2,row,v->number,0x67ff);
        caption(s,p,142,7,2,row,"GEMS",0xff41);
        caption(s,p,194,7,2,row,score,0xffff);
        char stock[]="00";
        stock[0]+=(v->blocks/10)%10;stock[1]+=v->blocks%10;
        caption(s,p,241,7,2,row,"CUBE",0x6fff);
        caption(s,p,289,7,2,row,stock,0xffff);
    }
    if (v->done || v->paused) {
        if (row>=79 && row<155) bar(s,p,28,292,65535,0x0846);
        if (row==79 || row==154) bar(s,p,28,292,65535,0x57ff);
        caption(s,p,v->done?56:116,87,3,row,v->done?"ALL GEMS FOUND":"PAUSED",0xff65);
        if (v->done) {
            caption(s,p,90,109,2,row,"BEST",0x57ff);
            caption(s,p,141,109,2,row,v->record_time,0xffff);
        } else caption(s,p,70,109,2,row,v->builder?"OK CAMERA    BUILD":"OK CAMERA    SCOUT",0x57ff);
        caption(s,p,v->done?96:106,124,2,row,v->done?"OK PLAY AGAIN":"AUTO RESUME",0xffff);
        caption(s,p,71,139,2,row,"TRIGGER NEW ISLAND",0xb69c);
    } else {
        radar(s,p,row,v);
        if (row>=113 && row<=127)
            bar(s,p,abs(row-120)<=1?153:158,abs(row-120)<=1?167:162,65535,0x1085);
        if (row>=114 && row<=126)
            bar(s,p,row==120?154:159,row==120?166:161,65535,0xffff);
        if (v->animation && row>=35 && row<53) {
            bar(s,p,108,212,65535,0x0846);
            caption(s,p,116,39,2,row,"GEM FOUND",0xff65);
        } else if (v->notice_ticks && row>=35 && row<53) {
            const char *label=feedback[v->notice];
            int x=161-5*(int)strlen(label);
            bar(s,p,x-8,328-x,65535,0x0846);
            caption(s,p,x,39,2,row,label,v->notice<DUG?0xff06:0x5fff);
        }
        if (v->builder && row>=205 && row<229) {
            char info[]="BUILD --";
            int x=v->target_x,z=v->target_z;
            if (inside(x,z) && v->material[z][x]!=3) {
                unsigned h=v->height[z][x];
                info[6]='0'+h/10;
                info[7]='0'+h%10;
            }
            bar(s,p,220,313,65535,0x0846);
            caption(s,p,227,212,2,row,info,0x5fff);
        }
    }
}

static void timer_text(char out[12],unsigned ticks)
{
    if (ticks>599999) ticks=599999;
    snprintf(out,12,"%02u:%02u.%02u",ticks/6000,ticks/100%60,ticks%100);
}

void voxel_prepare(scene *s,island *v,bool pipeline)
{
    scene_begin(s,0x08a6);
    // Every terrain run clears both Z and color, with no gaps.
    s->layer_clears_from=23;
    s->user=v;
    s->layer=islands;
    timer_text(v->clock,v->ticks);
    if (v->done) timer_text(v->record_time,v->record);
    v->sn=gpu_sin(v->yaw);
    v->co=gpu_cos(v->yaw);
    v->next_column=0;
    const climate *t=&themes[(v->seed-1)%3];
    for (unsigned i=0;i<VIEW_H;i++) v->ripple[i]=hash2(i,v->ticks/14,0);
    v->ocean[0]=tint(t->water,t->clouds,17);
    v->ocean[1]=tint(t->water,t->clouds,24);
    v->ocean[2]=tint(t->water,t->clouds,30);
    if (!v->builder) {
        for (unsigned i=0;i<(HORIZON_Y+1)/2;i++) v->sky[i]=tint(t->dawn,t->sky,i);
    }
    v->target_x=v->x+v->sn*1.6f;
    v->target_z=v->z+v->co*1.6f;
    // Keep the entire old field immutable until its final display row.
    // Swap ownership instead of copying 38,400 bytes every frame.
    if (pipeline && v->draw) {
        v->display=v->draw;
        v->draw=v->display==v->color?s->previous:v->color;
    } else v->display=v->draw=v->color;
}

void voxel_column(island *v)
{
    unsigned i=v->next_column++;
    float f=(i-79.5f)/86;
    // Shift the projection vertically. On level ground the
    // reticle points about 1.6 m ahead at the block selected for edits.
    cast(v,i,v->sn+v->co*f,v->co-v->sn*f,v->builder?-25:HORIZON_Y);
    if (!v->quality && i+1<VIEW_W) {
        for (int y=0;y<VIEW_H;y++) v->draw[y][i+1]=v->draw[y][i];
        v->next_column++;
    }
}

void voxel_scene(scene *s,island *v)
{
    voxel_prepare(s,v,false);
    while (v->next_column<VIEW_W) voxel_column(v);
}
