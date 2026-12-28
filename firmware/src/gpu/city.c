// Palm Quay. Positive Z is north. One block every 32 metres, 100 ticks/s.
#include "city.h"
#ifdef GPU_RALLY
#include "phase.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ENTER=GUIDE, JOB=1024, MAP_KEY=TRIAL };
enum { BOARD=1, GET_CLOSE, SLOW, PARK, DELIVER, PAY, TIMEOUT, CRASH, ESCAPE, FINED, RESET, BLOCKED };
static const char *const alerts[]={"","DRIVE   SELECT JOB","MOVE CLOSER","STOP TO EXIT",
    "ON FOOT","REACH THE BEACON","DELIVERED","TIME UP","PATROL ALERT","LOST PATROL",
    "BUSTED   FINE 100","BACK ON ROAD","EXIT BLOCKED"};
static const struct {int x,z;const char *name;} jobs[]={
    {96,128,"UPTOWN"},{160,128,"MARKET"},{160,32,"ARCADE"},
    {32,32,"MARINA"},{0,160,"WEST PIER"},{96,192,"NORTH BAY"}};
enum { JOBS=sizeof jobs/sizeof jobs[0] };
static float sq(float x){return x*x;}
static float dist(float x,float z,float a,float b){return sq(x-a)+sq(z-b);}
static float bound(float x,float a,float b){return x<a?a:x>b?b:x;}
static float angle(float x){
    if(x>3.14159265f)x-=6.28318531f;
    if(x< -3.14159265f)x+=6.28318531f;
    return x;
}
static float axis(float x){return bound((int)((x+16)/32)*32,0,CITY_MAX);}
static bool open_at(float x,float z,float r)
{
    return x>=r-7 && z>=r-7 && x<=CITY_MAX+7-r && z<=CITY_MAX+7-r &&
           (fabsf(x-axis(x))<=8-r || fabsf(z-axis(z))<=8-r);
}
static void notify(city *v,int what){v->notice=what;v->flash=125;}
static int nearby(const city *v)
{
    int which=-1;
    float best=25;
    for(int i=0;i<CITY_CARS;i++){
        float d=dist(v->x,v->z,v->cars[i].x,v->cars[i].z);
        if(d<best){best=d;which=i;}
    }
    return which;
}
static void doors(city *v)
{
    if(v->driving){
        if(fabsf(v->speed)>2){notify(v,SLOW);return;}
        for(int i=0;i<4;i++){
            float a=v->yaw+i*1.57079633f;
            float x=v->x-2.6f*gpu_cos(a),z=v->z+2.6f*gpu_sin(a);
            if(!open_at(x,z,.35f))continue;
            v->x=x;v->z=z;v->speed=0;v->driving=0;
            notify(v,PARK);return;
        }
        notify(v,BLOCKED);
    }else{
        int i=nearby(v);
        if(i<0){notify(v,GET_CLOSE);return;}
        cab a=v->cars[i];
        v->x=a.x;v->z=a.z;v->yaw=v->look=a.yaw;v->driving=i+1;
        v->speed=0;notify(v,BOARD);
    }
}
static cab traffic(unsigned t,int i)
{
    // Offset lanes on two-way streets. Wrap only outside the quay.
    float s=(int)((t*(8u+i%4)+i*3711u)%22200)*.01f-15;
    int dir=i&1?-1:1;
    float cross=(int)((i/2+3)%7)*32+dir*2.35f;
    if(dir<0)s=CITY_MAX-s;
    if(i>=14)return (cab){s,CITY_MAX-cross,dir*1.57079633f};
    return (cab){cross,s,dir>0?0:3.14159265f};
}
// Walkers keep their position and reaction even after leaving the view.
static void crowd(city *v)
{
    for(int i=0;i<CITY_WALKERS;i++){
        pedestrian *a=&v->people[i];
        if(a->down){
            if(!--a->down){
                a->z=v->z>96?0:192;
                a->direction=v->z>96?1:-1;
            }
            continue;
        }
        a->z+=a->direction*(a->panic?.052f:.014f+.002f*(i%3));
        if(a->panic)a->panic--;
        if(a->z>196)a->direction=-1;
        if(a->z< -4)a->direction=1;
    }
}

static void dispatch(city *v)
{
    float z=axis(v->z);
    v->police=(cab){axis(v->x),z+(z>96?-32:32),0};
    v->officer_hp=3;
    v->backup=0;
    v->deployed=false;
}
static void wanted(city *v,int level)
{
    if(!v->heat)dispatch(v);
    if(v->stars<level)v->stars=level;
    v->heat=1750+500*(v->stars-1);
    v->escape=0;
}
static void release_patrol(city *v)
{
    v->heat=v->caught=v->stars=v->backup=v->return_fire=0;
    v->deployed=false;
}
static void busted(city *v)
{
    v->cash=v->cash>100?v->cash-100:0;
    v->clock=0;v->health=100;v->speed=0;
    release_patrol(v);
    notify(v,FINED);
}

// Test the finite line of sight against the same 16 m blocks as the
// projector. Cars occupy a conservative disc at chest height.
static bool obstructs(cab a,float x,float z,float dx,float dz,float length2)
{
    float t=((a.x-x)*dx+(a.z-z)*dz)/length2;
    return t>0 && t<1 && dist(a.x,a.z,x+dx*t,z+dz*t)<1.32f;
}
static bool visible(const city *v,float x,float z)
{
    float dx=x-v->x,dz=z-v->z,len=dx*dx+dz*dz;
    if(len<.1f)return true;
    float iz=1/(fabsf(dz)<.00001f?.00001f:dz);
    for(int j=0;j<6;j++){
        float a=(32*j+8-v->z)*iz,b=a+16*iz;
        float start=fmaxf(0,fminf(a,b)),stop=fminf(1,fmaxf(a,b));
        if(stop<start)continue;
        float l=v->x+start*dx,r=v->x+stop*dx;
        for(int i=0;i<6;i++){
            if(fmaxf(l,r)>=32*i+8 && fminf(l,r)<=32*i+24)return false;
        }
    }
    for(int i=0;i<CITY_CARS;i++)
        if(i+1!=v->driving && obstructs(v->cars[i],v->x,v->z,dx,dz,len))return false;
    for(int i=0;i<28;i++)
        if(obstructs(traffic(v->ticks,i),v->x,v->z,dx,dz,len))return false;
    return true;
}
typedef struct {int id;float side,depth;} lock_on;
static lock_on aim(const city *v)
{
    float sn=gpu_sin(v->look),cs=gpu_cos(v->look);
    float best=1;
    lock_on target={-1,0,14};
    for(int i=0;i<=CITY_WALKERS;i++){
        float x,z;
        if(i==CITY_WALKERS){
            if(!v->heat || !v->deployed || v->backup)continue;
            x=v->police.x;z=v->police.z;
        }else{
            const pedestrian *a=v->people+i;
            if(a->down)continue;
            x=a->x;z=a->z;
        }
        float dx=x-v->x,dz=z-v->z;
        float depth=sn*dx+cs*dz,side=cs*dx-sn*dz;
        if(depth<.1f || depth>(v->weapon?24:35))continue;
        float score=fabsf(side)/(.55f+depth*.23f)+depth*.003f;
        if(score>=best || !visible(v,x,z))continue;
        target=(lock_on){i,side,depth};best=score;
    }
    return target;
}
static void shoot(city *v)
{
    lock_on target=aim(v);
    v->gunshot=true;v->shots++;v->muzzle=7;
    v->cooldown=v->weapon?10:29;
    if(!--v->rounds[v->weapon])v->reload=v->weapon?150:105;
    for(int i=0;i<CITY_WALKERS;i++){
        pedestrian *a=v->people+i;
        if(!a->down && dist(v->x,v->z,a->x,a->z)<32*32){
            a->panic=520;a->direction=a->z>=v->z?1:-1;
        }
    }
    if(target.id==CITY_WALKERS){
        if(--v->officer_hp==0){v->backup=350;v->caught=0;}
        wanted(v,3);
    }else if(target.id>=0){
        pedestrian *a=&v->people[target.id];
        a->panic=0;a->down=1800;
        wanted(v,2);
    }else wanted(v,1);
    if(target.id>=0)v->hitmark=14;
}
static void combat(city *v,unsigned keys,unsigned pressed)
{
    if(v->injury)v->injury--;
    if(v->return_fire)v->return_fire--;
    if(v->muzzle)v->muzzle--;
    if(v->hitmark)v->hitmark--;
    if(v->cooldown)v->cooldown--;
    if(v->reload && !--v->reload)v->rounds[v->weapon]=v->weapon?24:10;
    if(!v->heat && v->health<100 && v->ticks%20==0)v->health++;
    if(v->driving){v->stance=0;return;}
    v->walk_phase=angle(v->walk_phase+v->speed*(fabsf(v->speed)>5?.016f:.023f));
    float goal=((keys&128) || v->cooldown || v->reload)?.99f:0;
    v->stance+=bound(goal-v->stance,-.055f,.19f);
    if((pressed&JOB) && !v->reload)v->weapon^=1;
    if((keys&128) && !v->cooldown && !v->reload)shoot(v);
}
static void pursuit(city *v)
{
    if(v->backup){
        if(!--v->backup)dispatch(v);
        return;
    }
    cab *p=&v->police;
    float dx=v->x-p->x,dz=v->z-p->z;
    float d=sqrtf(dx*dx+dz*dz);
    if(d>45)v->escape++;else v->escape=0;
    if(v->escape>350 || !--v->heat){
        release_patrol(v);notify(v,ESCAPE);return;
    }
    if(!v->deployed && !v->driving && d<15 && visible(v,p->x,p->z)){
        v->deployed=true;v->cruiser=*p;v->retaliate=125;
        p->x+=bound(dx,-1,1);p->z+=bound(dz,-1,1);
        if(!open_at(p->x,p->z,.35f))*p=v->cruiser;
    }
    if(v->deployed && d>28 && v->driving){
        *p=v->cruiser;v->deployed=false;
        return;
    }
    if(d<(v->deployed?2.f:4.f) && fabsf(v->speed)<4)v->caught++;else v->caught=0;
    if(v->caught>=150){busted(v);return;}
    if(v->deployed && v->stars>=2 && d<22 && !v->driving){
        if(v->retaliate>0)v->retaliate--;
        if(!v->retaliate && visible(v,p->x,p->z)){
            v->return_fire=9;v->injury=24;v->retaliate=v->stars==3?77:116;
            v->health-=20;
            if(v->health<=0){busted(v);return;}
        }
        if(d<7 && visible(v,p->x,p->z))return;
    }
    // Move to the next intersection before changing streets. In the
    // same corridor the patrol can close directly on the driver.
    float ax=axis(p->x),az=axis(p->z);
    bool shared_x=fabsf(p->x-ax)<=7 && fabsf(v->x-ax)<=7;
    bool shared_z=fabsf(p->z-az)<=7 && fabsf(v->z-az)<=7;
    if(!shared_x && !shared_z){
        bool horizontal=fabsf(p->x-ax)>.14f;
        bool vertical=fabsf(p->z-az)>.14f;
        if(!horizontal && !vertical)horizontal=fabsf(dx)>fabsf(dz);
        if(horizontal){
            dz=az-p->z;
            dx=fabsf(v->x-ax)<=7?ax-p->x:copysignf(10,dx);
        }else{
            dx=ax-p->x;
            dz=fabsf(v->z-az)<=7?az-p->z:copysignf(10,dz);
        }
    }
    float len=sqrtf(dx*dx+dz*dz),step=fminf(1,(v->deployed?.043f:.123f)/fmaxf(len,.001f));
    if(open_at(p->x+dx*step,p->z+dz*step,1)){
        p->x+=dx*step;p->z+=dz*step;
    }
    p->yaw=atan2f(dx,dz);
}
static void impact(city *v)
{
    if(fabsf(v->speed)>8 && !v->hit){
        wanted(v,1);v->hit=55;notify(v,CRASH);
    }
    v->speed*=-.22f;
}
void city_tick(city *v,unsigned keys,unsigned pressed)
{
    if(pressed&PAUSE){v->paused=!v->paused;return;}
    if(v->paused)return;
    if(pressed&MAP_KEY)v->map=!v->map;
    if(v->map)return;
    v->ticks++;
    if(v->hit)v->hit--;
    if(v->flash)v->flash--;
    if(pressed&ENTER)doors(v);
    if(pressed&RESET_CAR){
        v->x=axis(v->x);v->z=axis(v->z);v->yaw=v->look=v->speed=0;
        notify(v,RESET);
    }
    if(v->driving && (pressed&JOB) && !v->clock){
        v->clock=4500;notify(v,DELIVER);
    }
    int steer=!!(keys&RIGHT)-!!(keys&LEFT);
    float turn=steer*.027f;
    v->brake=(keys&BRAKE)!=0;
    if(v->driving){
        float speed=v->speed;
        int model=v->driving%3;
        float cap=model==1?29:model?24:21;
        if(keys&BRAKE)speed-=speed>0?.19f:.066f;
        else if(keys&GO)speed+=speed<0?.16f:.10f;
        else speed-=bound(speed,-.036f,.036f);
        if(keys&128)speed*=.973f;
        v->speed=bound(speed,-7,cap);
        turn=steer*bound(speed*.0035f,-.020f,.020f)*((keys&128)?1.8f:1);
    }else v->speed=((keys&GO)?1:(keys&BRAKE)?-.65f:0)*((keys&256)?7:4);
    v->yaw=angle(v->yaw+turn);
    v->look=angle(v->look+.096f*angle(v->yaw-v->look));
    float x=v->x+.01f*v->speed*gpu_sin(v->yaw),z=v->z+.01f*v->speed*gpu_cos(v->yaw);
    bool clear=open_at(x,z,v->driving?1.2f:.35f);
    for(int i=0;i<CITY_CARS;i++)if(i+1!=v->driving){
        float d=dist(x,z,v->cars[i].x,v->cars[i].z);
        if(d<(v->driving?7.f:1.55f) && d<dist(v->x,v->z,v->cars[i].x,v->cars[i].z))clear=false;
    }
    if(v->driving && !v->hit)for(int i=0;i<28;i++){
        cab t=traffic(v->ticks,i);
        if(dist(x,z,t.x,t.z)<3.6f && fabsf(v->speed)>8){clear=false;break;}
    }
    if(clear){
        v->x=x;v->z=z;v->step+=v->speed*.01f;
        if(fabsf(v->step)>8192)v->step=0;
    }
    else impact(v);
    if(v->driving)v->cars[v->driving-1]=(cab){v->x,v->z,v->yaw};
    crowd(v);
    combat(v,keys,pressed);
    if(v->heat)pursuit(v);
    if(v->clock){
        if(v->driving && dist(v->x,v->z,jobs[v->task].x,jobs[v->task].z)<36){
            v->cash+=100+v->clock/25;
            if(v->cash>99999)v->cash=99999;
            v->jobs++;v->task=(v->task+1)%JOBS;
            v->clock=0;notify(v,PAY);
        }else if(!--v->clock)notify(v,TIMEOUT);
    }
    race *r=&v->motor;
    r->elapsed=v->ticks;r->cars[0].s=v->step;r->cars[0].v=fabsf(v->speed);
    r->braking=v->brake;r->camera_yaw=v->look;r->model=(v->driving+1)%3;
    r->car.gas=(keys&GO)!=0;r->car.rpm=930+fabsf(v->speed)*194;
    r->car.rack=steer;r->car.wheel[0].surface=1;r->impact=v->hit;
    r->skid=(keys&128) && fabsf(v->speed)>5;
    r->cue=(v->heat && v->ticks%90<34)?12:v->notice==PAY && v->flash>90?4:0;
}
void city_demo(city *v)
{
    // Repeat the northbound run for the hands-off USB workload.
    unsigned controls=v->z<166?GO:BRAKE;
    if(!v->driving){
        controls=GO|256;
        if(v->heat)controls|=128;
    }
    city_tick(v,controls,v->ticks==0?JOB:0);
}

// Bake six repeating 32 by 64 window strips once at launch. Transpose
// the maps for the column projector and keep them in the game arena.
static void facades(city *v)
{
    // One sunlit and one cool shaded face per material. Bands are
    // horizontal balcony slabs with recessed glass, at roughly 3 m intervals.
    static const uint16_t finish[][3]={
        {0xf736,0xe634,0x33f0}, // ivory limestone, green awnings
        {0xf632,0xdd4f,0x9aa7}, // faded coral, brick red
        {0xded7,0xbdf4,0x556f}  // pale sage, canvas
    };
    for(int k=0;k<6;k++)for(int x=0;x<32;x++)for(int y=0;y<64;y++){
        int kind=k/2;
        const uint16_t *f=finish[kind];
        int u=x%8,h=(y+8)%12;
        unsigned seed=(x/8*37+y/12*13+kind)*1877u;
        uint16_t c=f[0];
        if(y<16){
            // Shopfronts, masonry columns, striped fabric and valance.
            if(y<2)c=0x9c70;
            else if(y<10 && x%16>1){
                c=u==1?0x31c8:y>7?0x2146:y>4?0x538f:0x322a;
                if(u==3 && y<8)c=0x7471;
            }else if(y==10)c=0x62cb;
            else if(y<=13 && y>=11)c=(x&3)?f[2]:0xff36;
            else if(y==15)c=0xffbc;
        }else{
            int inset=kind==1?u>1 && u<6:x%16>2 && x%16<15;
            if(h==0)c=0xffbc;
            else if(h==11)c=0x9c50;
            else if(h>=9)c=f[1];
            else if(h>=3 && inset){
                c=seed%9<2?0xa512:h<6?0x42eb:0x6c50;
                if(u==1 || h==8)c=0x29c8;
                if(u==5)c=0x8cf3;
            }else if(h==2 && inset)c=0xf798;
            if(kind==0 && h<5 && x%16>1){
                if(h==4)c=0x636b;
                else if(h==1 || !(x%3))c=0xef37;
            }
        }
        v->facade[k][x][y]=(k&1)?tint(0x2948,c,11):c;
    }
}
void city_begin(city *v)
{
    memset(v,0,sizeof *v);
    v->quality=2;v->x=96;v->z=44;v->driving=1;
    v->cars[0]=(cab){96,44,0};
    v->cars[1]=(cab){91,57,0};v->cars[2]=(cab){101,84,3.14159265f};
    for(int i=3;i<CITY_CARS;i++)v->cars[i]=(cab){(i-3)*32+5,18+(i*3%5)*32,0};
    v->motor.model=2;v->motor.mode=RACING;v->motor.car.rpm=930;
    v->health=100;v->rounds[0]=10;v->rounds[1]=24;
    for(int i=0;i<CITY_WALKERS;i++){
        int lane=i/6;
        v->people[i]=(pedestrian){32*(lane/2)+(lane&1?6:-6),
            32*(i%6)+8+(lane*13)%17,0,0,(i+lane)&1?1:-1};
    }
    facades(v);
}
void city_preset(city *v,unsigned i)
{
    if(i==1)city_tick(v,0,ENTER);
    if(i==2)city_tick(v,0,JOB);
    if(i==3){v->x=0;v->z=90;v->look=v->yaw=-.45f;}
    if(i==4){wanted(v,1);v->heat=1200;v->police=(cab){94,62,0};v->look=-.26f;}
    if(i==5){v->map=true;v->clock=3500;}
    if(i==6)v->paused=true;
    if(i==7){
        city_tick(v,0,ENTER);v->weapon=1;
        wanted(v,2);v->police=(cab){94,57,0};
        city_tick(v,128,0);
    }
}

// Intersect one camera ray with the street grid. Blocks are 16 m square
// with an 8 m setback. Parameter t is forward depth, not radial distance.
void city_column(city *v,int x)
{
    float slope=(x-159.5f)/180;
    float dx=v->sn+slope*v->cs,dz=v->cs-slope*v->sn;
    float ox=v->cam_x,oz=v->cam_z;
    float nearest=120,wall_u=0;
    int style=0,storeys=0;
    // Each ray can hit only the facing plane of each block row or
    // column. Reject gaps using the 32 m period, nearest plane first.
    for(int face=0;face<2;face++){
        float along=face?dx:dz,across=face?dz:dx;
        if(fabsf(along)<.00001f)continue;
        float start=face?ox:oz,side=face?oz:ox;
        float inv=1/along;
        int dir=along>0?1:-1;
        for(int k=dir>0?0:5;k>=0 && k<6;k+=dir){
            float t=(32*k+(dir>0?8:24)-start)*inv;
            if(t<1)continue;
            if(t>=nearest)break;
            float u=side+t*across;
            if(u<8 || u>184)continue;
            int n=(int)u>>5;
            if(u<32*n+8 || u>32*n+24)continue;
            int i=face?k:n,j=face?n:k;
            nearest=t;wall_u=u;
            style=((i+2*j)%3)*2+(dir>0);
            storeys=2+(i*11+j*7+i*j)%4+((i+3*j)%7==0?4:0);
            break;
        }
    }
    v->wall[x].depth=(int)(nearest*256);
    if(!storeys){v->wall[x].top=240;v->wall[x].bottom=0;return;}
    v->wall[x].top=(int)(95+(v->eye-storeys*3.1f)*180/nearest);
    v->wall[x].bottom=(int)(95+v->eye*180/nearest);
    v->wall[x].column=v->facade[style][(int)(wall_u*4)&31];
    v->wall[x].delta=(int)(nearest*4*256/180);
}
enum { VEHICLE, COP, PALM, PERSON, SIGNAL, TARGET, LAMP, SAIL, CAFE };
enum { MOVING=1, FLEEING=2, FALLEN=4, OFFICER=8, FLASHING=16 };
static void place(city *v,float x,float z,int type,int variant)
{
    float dx=x-v->cam_x,dz=z-v->cam_z;
    float depth=dx*v->sn+dz*v->cs;
    if(depth<1.6f || depth>95)return;
    if(!v->quality && depth>50 && (type==PALM || type==VEHICLE || type==PERSON))return;
    float scale=180/depth;
    int mid=(int)(160+(dx*v->cs-dz*v->sn)*scale);
    float width=type==LAMP?1.9f:type==SAIL?7.f:type==CAFE?3.2f:type==PALM?4.6f:type==PERSON?.76f:type==SIGNAL?.85f:type==TARGET?3.f:
                (variant&4)?3.95f:2.f;
    float height=type==LAMP?6:type==SAIL?8:type==CAFE?2.9f:type==PALM?7.2f:type==PERSON?1.84f:type==SIGNAL?4.4f:type==TARGET?5:1.55f;
    int w=(int)(scale*width+.5f),h=(int)(scale*height+.5f);
    if(mid+w/2<0 || mid-w/2>=320 || w<2)return;
    int d=(int)(depth*256),i=v->count;
    if(i==CITY_PROPS){if(d>=v->props[0].depth)return;
        memmove(v->props,v->props+1,(--i)*sizeof(landmark));}
    else v->count++;
    while(i && v->props[i-1].depth<d){v->props[i]=v->props[i-1];--i;}
    v->props[i]=(landmark){mid,95+(int)(scale*v->eye),w,h,d,type,variant};
}
static void automobile(city *v,cab a,int paint,int type)
{
    float side=gpu_sin(a.yaw-v->look);
    place(v,a.x,a.z,type,paint|(fabsf(side)>.55f?4:0)|(gpu_cos(a.yaw-v->look)<0?8:0));
}

// Each contiguous interval becomes one opaque FPGA span. The near ground
// uses pixel centres, and the distant grid fades before it aliases.
static void pavement(scene *s,packet *p,int y,int front)
{
    city *v=s->user;
    if(front || y<103 || v->map)return;
    float d=v->eye*180/(y-95);
    int sx=(int)(d*v->cs*(4096.f/180)),sz=(int)(-d*v->sn*(4096.f/180));
    int a=(int)((v->cam_x+v->sn*d)*4096)-160*sx;
    int b=(int)((v->cam_z+v->cs*d)*4096)-160*sz;
    int start=0,prev=-1;
    int stride=y<118 || !v->quality?4:2;
    for(int x=0;x<320;x+=stride,a+=sx*stride,b+=sz*stride){
        int u=abs(((a+65536)&131071)-65536),w=abs(((b+65536)&131071)-65536);
        int near=u<w?u:w,far=u>w?u:w;
        int c=0x630b;
        if(a< -28672 || b< -28672 || a>815104 || b>815104)
            c=y<110?0x4496:0x3493;
        else if(near>=20480)c=near<21700?0xff59:near<22400?0x942f:0xd674;
        else if(!s->cheap && y>=116){
            if(near<600 && far>22000 && (far&16384))c=0xeeca;
            else if(near>18300 && near<19100 && far>22500)c=0xf779;
            else if(far>24000 && far<30720 && near<16900 && (near&2048))c=0xded7;
            else if(near>12700)c=0x6b4c;
        }
        if(prev!=c){
            if(x)bar(s,p,start,x,2,prev);
            start=x;prev=c;
        }
    }
    bar(s,p,start,320,2,prev);
}

static void band(uint16_t *p,int x,int end,unsigned c)
{
    if(x<0)x=0;
    if(end>320)end=320;
    for(;x<end;x++)p[x]=c;
}
// Draw a strip of a billboard only where the depth of the wall permits it.
static void part(const city *v,uint16_t *p,const landmark *o,int a,int b,unsigned c)
{
    int l=o->x+o->w*a/32,r=o->x+o->w*b/32;
    if(l<0)l=0;
    if(r>320)r=320;
    for(int i=l;i<r;i++)if(o->depth<v->wall[i].depth)p[i]=c;
}
static void actor(const city *v,uint16_t *p,const landmark *o,int y)
{
    int j=o->y-y;
    if(j<0 || j>=o->h)return;
    if(j<=o->h/13 && o->type!=TARGET){
        int w=o->type==PERSON?19:o->type==PALM?7:16;
        part(v,p,o,-w,w+4,0x39c7);
    }
    int h=j*32/o->h;
    switch(o->type){
    case PALM:
        if(h<25){
            int bend=(h-25)*(h-25)/140;
            part(v,p,o,bend-1,bend+1,h%3?0x7288:0x8b2a);
            if(h<9)part(v,p,o,bend-2,bend-1,0x52a7);
        }
        // Curved overlapping fronds, sun along the upper edge.
        if(h>=17){
            static const char *const leaves[]={
                "    a                    a    ",
                "   aa                   aa    ",
                "  aa   a              a  a    ",
                "  aa  aa             aa   a   ",
                "  ab aaa     a       aaa  aa  ",
                "  bbaabaa   aa    a   aaabaa  ",
                " bbbbbbbaaa aa  aaaaaaaabbbba ",
                " bbbbccccbbbbaabbbaabbccbbbbba",
                "bbc     cbbbbbbbbbbbc      cbb",
                "c     bbbbccbccbbbccbbbb     c",
                "   bbbbcc  bbbccbb   cbbbb    ",
                "  bbc     bbbc  cbb     cbb   ",
                " bc      bbc     cbb      cb  ",
                "        bb         cb         ",
                "       c            c         "};
            const char *leaf=leaves[h-17];
            for(int i=0;i<30;){
                int first=i;char k=leaf[i++];
                while(i<30 && leaf[i]==k)i++;
                if(k!=' ')part(v,p,o,first-15,i-15,k=='c'?0x85a9:k=='b'?0x4467:0x2b25);
            }
        }
        break;
    case SIGNAL:
        part(v,p,o,-2,2,0x190b);
        if(h>21)part(v,p,o,-9,9,0x1028);
        if(h>=24 && h<=26)part(v,p,o,-5,5,(v->ticks/420)%2?0x3ff4:0xf9c6);
        break;
    case SAIL:
        if(h<=3)part(v,p,o,-15+h,15-h,h==3?0xffdb:0x426b);
        else{
            part(v,p,o,0,1,0x732f);
            int w=(31-h)/2;
            if(w>1)part(v,p,o,1,1+w,h==9?0xdaaa:0xffbb);
            if(w>4)part(v,p,o,3-w,0,o->variant&1?0xedea:0xc658);
        }
        break;
    case LAMP:
        part(v,p,o,-2,0,0x39c7);
        if(h==30)part(v,p,o,-15,0,0x4ab0);
        if(h==29)part(v,p,o,-15,-7,0xff75);
        if(h<3)part(v,p,o,-3,1,0x2946);
        break;
    case CAFE:
        part(v,p,o,-1,1,0x730b);
        if(h>=22){
            int w=16-(h-22)*3/2;
            part(v,p,o,-w,w,o->variant&1?0xcf57:0xc286);
            part(v,p,o,-w/2,-w/5,0xffbb);part(v,p,o,w/5,w/2,0xffbb);
        }else if(h==8 || h==9)part(v,p,o,-8,8,0x92e5);
        else if(h<7){part(v,p,o,-11,-8,0x51e6);part(v,p,o,8,11,0x51e6);}
        break;
    case PERSON:{
        static const uint16_t clothing[]={0xf54b,0x2c74,0x9ca5,0xd66f,0xb9ed};
        bool cop=o->variant&OFFICER;
        unsigned shirt=cop?0x29f0:clothing[o->variant>>5];
        if(o->variant&FALLEN){
            if(h<4){
                part(v,p,o,-28,-5,0x1947);part(v,p,o,-5,16,shirt);
                part(v,p,o,16,24,0x7a47);
            }
            break;
        }
        int stride=((int)(v->ticks/((o->variant&FLEEING)?6:13))%3-1)*3;
        if(h<12){
            part(v,p,o,-9-stride,-2-stride,h<2?0xffff:0x10ac);
            part(v,p,o,2+stride,9+stride,h<2?0xffff:0x2130);
        }else if(h<25){
            int w=h<15?9:h==24?10:12;
            part(v,p,o,-w,w,h<15?0x2167:shirt);
            if(h>14 && h<23){
                part(v,p,o,-w-2,-w+1,h<20?0xb386:0xc429);
                part(v,p,o,w-1,w+2,h<20?0xdaea:0xf60e);
            }
            if(h>20 && h<24)part(v,p,o,-5,6,cop?0xfec5:shirt);
            if(cop && h>=18 && h<=21){
                part(v,p,o,7,18,0x0822);
                if(o->variant&FLASHING)part(v,p,o,18,26,0xff4a);
            }
        }else{
            int w=h==25?3:h==31?4:6;
            part(v,p,o,-w,w,h<28?0xbaea:0x3145);
            if(cop && h>28)part(v,p,o,-8,9,0x1046);
        }
        break;
    }
    case TARGET:
        if(h>21) {
            int w=h-21;
            part(v,p,o,-w,w,0xffca);
        }else if(h<3)part(v,p,o,-15,15,0xff88);
        else if(h<16){part(v,p,o,-13,-11,0xfcc1);part(v,p,o,11,13,0xfcc1);}
        break;
    default:{
        static const uint16_t paints[]={0xe569,0x44b2,0xa9a5,0xc658};
        unsigned c=o->type==COP?0xf779:paints[o->variant&3];
        if(h<7){
            part(v,p,o,-15,-9,0x0823);part(v,p,o,9,15,0x0823);
        }
        if(h>=4 && h<19){
            part(v,p,o,-16,16,h<7?0x1085:h==18?0xeef7:c);
            if((o->variant&4) && h<12){
                int r=4-abs(h-6)/2;
                part(v,p,o,-10-r,-10+r,0x1823);part(v,p,o,10-r,10+r,0x1823);
                if(h<9){part(v,p,o,-12,-8,0x9cf3);part(v,p,o,8,12,0x9cf3);}
            }
            if(h>=11 && h<16 && !(o->variant&4)){
                unsigned light=o->variant&8?0xfff7:0xf802;
                part(v,p,o,-15,-8,light);part(v,p,o,8,15,light);
            }
            if(o->type==COP && h==16)part(v,p,o,-16,16,0x1910);
            if(h==9)part(v,p,o,-4,4,0xffff);
        }else if(h>=19 && h<29){
            int w=14-(h-19)/2;
            part(v,p,o,-w,w,h>26?c:0x29e8);
            if(o->variant&4)part(v,p,o,-1,1,c);
        }else if(h>=29 && o->type==COP)
            part(v,p,o,-7,7,v->ticks%30<15?0xf801:0x257f);
        break;
    }}
}

enum { NIGHT=0x10e4, CYAN=0x8ef6, GOLD=0xfed0, PINK=0xfaeb, PAPER=0xfffc };
static void chart(const city *v,uint16_t *p,int y)
{
    int scale=v->map?24:8;
    int x0=v->map?88:9,y0=v->map?44:182;
    int n=6*scale;
    if(y<y0-4 || y>y0+n+4)return;
    band(p,x0-4,x0+n+5,NIGHT);
    if(y<y0 || y>y0+n)return;
    int row=y-y0;
    band(p,x0,x0+n+1,0x8c91);
    if(row%scale)for(int j=0;j<6;j++)
        band(p,x0+j*scale+1,x0+(j+1)*scale,0x21e7);
    for(int j=0;j<CITY_CARS+3;j++){
        int i=j<CITY_CARS?j:j-CITY_CARS-3;
        if((i==-3 && !v->heat) || (i>=0 && (!v->map || v->driving==i+1)))continue;
        float x=i==-3?v->police.x:i==-2?jobs[v->task].x:i==-1?v->x:v->cars[i].x;
        float z=i==-3?v->police.z:i==-2?jobs[v->task].z:i==-1?v->z:v->cars[i].z;
        int dx=x0+(int)(x*scale/32+.5f),dy=row-n+(int)(z*scale/32+.5f);
        int radius=i<0?2:1;
        if(abs(dy)<=radius)band(p,dx-radius,dx+radius+1,i==-3?PINK:i==-2?GOLD:i==-1?CYAN:PAPER);
        if(i==-1)for(int k=3;k<8;k++)
            if(dy==-(int)(k*v->cs))band(p,dx+(int)(k*v->sn),dx+(int)(k*v->sn)+1,CYAN);
    }
}
// Transparent objective list. Outline against both clouds and shadowed glass.
static void lettering(uint16_t *p,int x,int y,int size,const char *msg,unsigned c)
{
    if(y< -1 || y>size*5+1)return;
    street_label(p,x-1,y,size,msg,NIGHT);
    street_label(p,x+1,y,size,msg,NIGHT);
    street_label(p,x,y+1,size,msg,NIGHT);
    street_label(p,x,y-1,size,msg,NIGHT);
    street_label(p,x+1,y-2,size,msg,NIGHT);
    street_label(p,x,y,size,msg,c);
}
static void objective(uint16_t *p,int y,const char *msg,unsigned c)
{
    if(abs(y-5)<5){
        int w=5-abs(y-5);
        band(p,10-w,11+w,NIGHT);
        band(p,11-w,10+w,c);
    }
    lettering(p,20,y,2,msg,c);
}
// Bevelled, forward-leaning figures. Construct a row mask for the whole
// digit before adding its keyline so the lit segments join cleanly.
static unsigned figure(unsigned code,int y)
{
    if(y<0 || y>=21)return 0;
    int a=y<10?0:1;
    unsigned bits=0;
    if((code&(a?16:32)) && y>1 && y<19)bits|=15;
    if((code&(a?4:2)) && y>1 && y<19)bits|=15<<9;
    if((y<4 && (code&1)) || (y>=17 && (code&8)) ||
       (y>=9 && y<12 && (code&64)))bits|=y==0 || y==20?0x7fc:0xffe;
    if(y==1 || y==19)bits&=0xffe;
    return bits<<((23-y)/6+1);
}
static void digits(uint16_t *p,int x,int y,const char *number,unsigned base,unsigned low)
{
    static const unsigned segments[]={63,6,91,79,102,109,125,7,127,111};
    unsigned color=y<2?PAPER:y<10?base:y<19?low:tint(low,NIGHT,22);
    for(;*number;number++,x+=16){
        unsigned code=segments[*number-'0'];
        unsigned row=figure(code,y);
        unsigned edge=row|figure(code,y-1)|figure(code,y+1)|figure(code,y-2);
        edge|=(edge<<1)|(edge>>1);
        for(int i=0;edge;i++,edge>>=1,row>>=1)
            if(edge&1)p[x+i]=row&1?color:0x0842;
    }
}
static void counters(const city *v,uint16_t *p,int y)
{
    int j=y-210;
    if(j< -1 || j>23)return;
    // Foreshortened stack of banknotes.
    if(j>=2 && j<=20){
        int x=74+(20-j)/4;
        band(p,x,x+28,0x0842);
        if(j>=16 && j<20)band(p,x+1,x+26,j&1?0x338b:0x8e32);
        if(j>=3 && j<=14){
            band(p,x+1,x+27,0xd7b5);
            if(j>=5 && j<=12)band(p,x+3,x+25,0x34ad);
            band(p,x+12,x+16,0xff75);
        }
    }
    digits(p,105,j,v->balance,0xbff5,0x4e70);
    if(!v->driving){
        lettering(p,207,j,2,v->ammo,v->reload?GOLD:PAPER);
        if(j>=14 && j<22){
            band(p,206,310,NIGHT);
            if(j>15 && j<20)band(p,208,208+v->health,v->injury || v->health<40?PINK:CYAN);
        }
        return;
    }
    int dy=j-12;
    if(abs(dy)<=12){
        int w=(int)sqrtf(144-dy*dy);
        band(p,221-w,222+w,0x0842);
        if(w>=3 && dy<=4){
            band(p,222-w,221+w,dy<0?0xff75:0xecc5);
            if(w>5)band(p,225-w,218+w,NIGHT);
        }
        int a=(int)(fabsf(v->speed)*.51f)-7;
        if(dy<=1 && dy>=-8){
            int x=221-dy*a/8;
            band(p,x-1,x+2,0xfb07);
        }
        if(abs(dy)<2)band(p,219,224,PAPER);
    }
    digits(p,236,j,v->speedo,0xff75,0xfcc4);
    lettering(p,291,j-14,1,"KM/H",PAPER);
}
#if defined(__GNUC__) && defined(__arm__)
__attribute__((noinline))
#endif
static void city_hud(const city *v,uint16_t *p,int y)
{
    if(y<=68){
        if(v->clock){
            lettering(p,6,y-6,2,jobs[v->task].name,GOLD);
            objective(p,y-21,v->driving?"DELIVER CARGO":"GET IN A CAR",PAPER);
            objective(p,y-36,v->goal,v->clock<1000?PINK:GOLD);
        }else{
            lettering(p,6,y-6,2,"FREE ROAM",GOLD);
            objective(p,y-21,v->driving?"SELECT  TAKE JOB":nearby(v)>=0?"MOVE  ENTER CAR":"FIND A CAR",PAPER);
            if(!v->driving && !v->heat && (!v->flash || v->notice==PARK))
                objective(p,y-36,"CH1 FIRE  SELECT GUN",PAPER);
        }
        if(v->heat){
            lettering(p,239,y-7,2,"WANTED",PINK);
            for(int i=0;i<v->stars;i++)if(abs(y-12)<5){
                int w=5-abs(y-12);
                band(p,224-12*i-w,225-12*i+w,NIGHT);
                band(p,225-12*i-w,224-12*i+w,GOLD);
            }
            if(y>=20 && y<26){
                band(p,221,312,NIGHT);
                if(y>20 && y<25)band(p,222,222+v->heat*88/(1750+500*(v->stars-1)),v->caught?PINK:GOLD);
            }
        }
        if(v->battery_warning || v->rate)
            lettering(p,238,y-(v->heat?30:7),2,v->battery_warning?"LOW BAT":v->fps,v->battery_warning?PINK:PAPER);
        if(v->flash && v->notice!=DELIVER && v->notice!=PARK && v->notice!=BOARD)
            objective(p,y-(v->clock?51:36),alerts[v->notice],GOLD);
    }
    if(!v->driving){
        int x=v->aim_x,d=y-v->aim_y;
        unsigned ink=v->hitmark?PINK:v->locked?GOLD:PAPER;
        if(abs(d)<=9){
            if(abs(d)<3){
                band(p,x-10,x-3,NIGHT);band(p,x+4,x+11,NIGHT);
                if(abs(d)<2){band(p,x-9,x-4,ink);band(p,x+5,x+10,ink);}
            }
            if(abs(d)>3){
                band(p,x-2,x+3,NIGHT);
                band(p,x-1,x+2,ink);
            }
            if(v->hitmark && abs(d)<5) {
                band(p,x-d-1,x-d+2,ink);band(p,x+d-1,x+d+2,ink);
            }
        }
        if(v->muzzle){
            int gleam=abs(y-113);
            if(gleam<9){
                int w=gleam<2?9:gleam<5?4:1;
                band(p,157-w,157+w+1,gleam>3?0xfe02:0xffff);
            }
        }
        if(v->injury){band(p,0,3,PINK);band(p,317,320,PINK);}
    }
    counters(v,p,y);
}
static void city_background(const scene *s,uint16_t *p,unsigned line)
{
    const city *v=s->user;
    int y=line;
    if(!v->map){
        int dy=y-54,dx=248-(int)(v->look*180);
        if(y>=41 && y<74){
            for(int i=0;i<5;i++){
                int centre=160+(int)(angle((i-2)*1.256637f+.12f-v->look)*180);
                int h=62-(i*11)%16-y;
                if(h>=0 && h<9){
                    int w=33-3*h;
                    band(p,centre-w,centre+w,y%3?0xef7c:0xe75c);
                    if(h<5)band(p,centre+w,centre+52-h*4,0xe75c);
                }
            }
        }
        if(abs(dy)<14){
            int radius=(int)sqrtf(196-dy*dy);
            band(p,dx-radius,dx+radius,0xfffb);
        }
        // Ground-space aggregate, expansion joints, offshore ripples and
        // cast shadows. Keep the high-frequency detail out of SPI packets.
        if(y>=103 && v->quality){
            float d=v->eye*180/(y-95);
            int sx=(int)(d*v->cs*(512.f/180)),sz=(int)(-d*v->sn*(512.f/180));
            int a=(int)((v->cam_x+v->sn*d)*512)-160*sx;
            int b=(int)((v->cam_z+v->cs*d)*512)-160*sz;
            for(int x=0;x<320;x++,a+=sx,b+=sz){
                if(y<=v->wall[x].bottom)continue;
                unsigned seed=((unsigned)(a>>6)*137u^(unsigned)(b>>6)*213u);
                if(p[x]==0x3493 || p[x]==0x4496){
                    if(((x/9+y*73u+v->ticks/24)*109u%59)<6)p[x]=0x6db6;
                    continue;
                }
                if(y>=118 && (p[x]==0x630b || p[x]==0x6b4c)){
                    if((seed&7)==0)p[x]+=0x0821;
                    if((seed&7)==3)p[x]-=0x0821;
                }else if(p[x]==0xd674 && ((a&1023)<37 || (b&1023)<37))p[x]=0xbdb3;
                if(a>0 && b>0 && a<94208 && b<96256 &&
                   (a&16383)>1408 && (a&16383)<12032 &&
                   (b&16383)>3072 && (b&16383)<12288)
                    p[x]=tint(0x10e5,p[x],10);
            }
        }
        for(int x=0;x<320;x++){
            int bottom=v->wall[x].bottom;
            if(y>=v->wall[x].top && y<=bottom){
                int t=((bottom-y)*v->wall[x].delta)>>8;
                p[x]=v->wall[x].column[t<64?t:16+(t-16)%48];
            }else if(!bottom && y<103 && y>56){
                unsigned u=x+1024+(int)(v->look*180);
                unsigned tower=(u/14*0x9e3779b9u)>>13;
                tower^=tower>>8;
                int roof=59+tower%38;
                if(y>87)p[x]=0x9676;
                if(y>=roof && u%14<12){
                    p[x]=u%14<4?0x8cf4:0xceba;
                    if((y-roof)%4==2)p[x]=0x7cb1;
                }
                if(y>95)p[x]=y<99?0x646e:0x5c33;
            }
        }
        for(int i=0;i<v->count;i++)actor(v,p,v->props+i,y);
    }else band(p,0,320,NIGHT);
}
static void foreground(const city *v,uint16_t *p,int y)
{
    if(!v->map)street_row(p,y);
    chart(v,p,y);
    if(v->map){
        street_label(p,89,y-18,2,"QUAY   /   NORTH",PAPER);
        street_label(p,56,y-198,2,"MINT YOU   GOLD JOB",GOLD);
        street_label(p,71,y-220,2,"TRIGGER  CLOSE MAP",PAPER);
    }else if(!v->paused)city_hud(v,p,y);
    if(v->paused && y>=48 && y<192){
        static const char *const text[]={"PALM QUAY","ARROWS   MOVE / DRIVE","MOVE     ENTER / EXIT","SELECT   TAKE JOB",
            "TRIGGER  MAP","CH1 SLIDE  CH2 RUN","CH1 FIRE  SELECT GUN","AUTO RESET  OK RESUME"};
        band(p,33,287,NIGHT);band(p,33,36,CYAN);
        int a=(y-52)/17;
        if(a>=0 && a<8)street_label(p,49,y-52-a*17,a?2:3,text[a],a==0?CYAN:a==7?GOLD:PAPER);
    }
}
// The handheld shares one background row between successive scanlines.
// Composite both foreground rows separately before the LCD DMA submission.
// Snapshots and the PC preview can request individual rows.
void city_pair(const scene *s,uint16_t *p,unsigned y)
{
    city_background(s,p,y);
    memcpy(p+320,p,640);
    foreground(s->user,p,y);
    foreground(s->user,p+320,y+1);
}
static void city_row(const scene *s,uint16_t *p,unsigned y)
{
    city_background(s,p,y);
    foreground(s->user,p,y);
}
void city_scene(scene *s,city *v)
{
    scene_begin(s,NIGHT);s->layer=pavement;s->composite=city_row;s->user=v;
    v->sn=gpu_sin(v->look);v->cs=gpu_cos(v->look);
    v->eye=v->driving?2.52f:1.87f;
    float back=v->driving?7.2f:2.95f,offset=v->driving?0:.48f;
    v->cam_x=v->x-v->sn*back+v->cs*offset;
    v->cam_z=v->z-v->cs*back-v->sn*offset;
    v->count=0;
    for(int y=0;y<240;y++)
        s->sky[y]=y<103?tint(0xff79,0x54dc,y*32/103):0x630b;
    for(int x=0;x<320;x++)city_column(v,x);
    for(int i=0;i<CITY_CARS;i++)if(i+1!=v->driving)
        automobile(v,v->cars[i],3-i%3,VEHICLE);
    for(int i=0;i<28;i++)automobile(v,traffic(v->ticks,i),i%4,VEHICLE);
    if(v->heat){
        automobile(v,v->deployed?v->cruiser:v->police,3,COP);
        if(v->deployed)place(v,v->police.x,v->police.z,PERSON,OFFICER|
            (v->backup?FALLEN:v->return_fire?FLASHING:MOVING));
    }
    for(int i=0;i<CITY_WALKERS;i++){
        const pedestrian *a=v->people+i;
        place(v,a->x,a->z,PERSON,(a->down?FALLEN:a->panic?FLEEING:MOVING)|((i%5)<<5));
    }
    for(int i=0;i<6;i++){
        float t=16+32*i;
        place(v,-25,t,SAIL,i);place(v,218,t,SAIL,i+1);
        place(v,t,-24,SAIL,i+2);place(v,t,220,SAIL,i+3);
    }
    for(int j=0;j<CITY_ROADS;j++)for(int i=0;i<CITY_ROADS;i++){
        float x=32*i,z=32*j;
        place(v,x+6,z+6,SIGNAL,0);
        place(v,x-6,z+8,PALM,0);
        if(v->quality)place(v,x+6,z-10,PALM,0);
        if(v->quality>1){
            if(j<6)place(v,x+5.4f,z+14,LAMP,0);
            if(i<6 && j<6)place(v,x+17,z+6,CAFE,i+j);
        }
    }
    float tx=jobs[v->task].x,tz=jobs[v->task].z;
    if(v->clock)place(v,tx,tz,TARGET,0);
    street_player(v,angle(v->yaw-v->look));
    if(!v->driving){
        lock_on t=aim(v);
        v->locked=t.id>=0;
        v->aim_x=160+(int)((t.side-offset)*180/(t.depth+back));
        v->aim_y=95+(int)((v->eye-1.15f)*180/(t.depth+back));
        if(v->reload)strcpy(v->ammo,"RELOAD");
        else snprintf(v->ammo,sizeof v->ammo,"%s %02d",v->weapon?"SMG":"PISTOL",v->rounds[v->weapon]);
    }
    snprintf(v->balance,sizeof v->balance,"%d",v->cash);
    snprintf(v->fps,sizeof v->fps,"%u FPS",v->rate/10);
    int distance=(int)sqrtf(dist(v->x,v->z,tx,tz));
    snprintf(v->goal,sizeof v->goal,"%d M   %d S",distance,(v->clock+99)/100);
    snprintf(v->speedo,sizeof v->speedo,"%03u",(unsigned)(fabsf(v->speed)*3.6f));
}
#endif
