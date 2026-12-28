#include "race.h"
#include <math.h>
#include "phase.h"
#include <string.h>

static float clamp(float x,float low,float high) {return x<low?low:x>high?high:x;}
#ifdef GPU_RALLY
#include "rally.inc"
#else
static float loop(float s)
{
    while (s>=TRACK) s-=TRACK;
    while (s<0) s+=TRACK;
    return s;
}

// Heading change per metre, with smooth transitions into each bend.
static float curvature(const race *r,float s)
{
    s=loop(s);
    static const float zones[][4]={
        {94,310,.008f,55},{352,546,-.011f,42},{680,859,.012f,48},
        {880,1010,-.013f,45},{1100,1210,.019f,28},{1240,1390,-.009f,34}
    };
    static const float mesa[][4]={
        {70,235,-.013f,40},{250,411,.014f,45},{480,594,-.019f,34},
        {602,774,.008f,35},{825,1038,-.012f,48},{1074,1210,.017f,37},
        {1220,1408,-.009f,60}
    };
    static const float park[][4]={
        {102,247,.014f,34},{288,432,-.011f,42},{475,612,.017f,32},
        {630,756,-.012f,34},{810,955,.009f,40},{1000,1130,-.017f,35},
        {1150,1230,.012f,27},{1280,1408,-.012f,40}
    };
    for (unsigned i=0;i<6+r->course;i++) {
        const float *z=r->course==2?park[i]:r->course?mesa[i]:zones[i];
        if (s>=z[0] && s<z[1])
            return z[2]*clamp(fminf(s-z[0],z[1]-s)/z[3],0,1);
    }
    return 0;
}

static float ground(const race *r,float s)
{
    float a=s*(6.283185307f/TRACK);
    if (r->course==2) return fmaf(2.45f,gpu_sin(a*3),-.73f*gpu_sin(a*7));
    if (r->course) return fmaf(-5.9f,gpu_sin(a*2),1.15f*gpu_sin(a*8));
    return fmaf(3.8f,gpu_sin(a*3),1.4f*gpu_sin(a*6));
}

void race_init(race *r)
{
    memset(r,0,sizeof *r);
    r->position=4;
    r->lap=1;
    r->quality=2;
    for (int i=0;i<4;i++) {
        r->cars[i].s=i*5;
        r->cars[i].x=i%2?1.6f:-1.6f;
    }
}

static float lane(const race *r,int i)
{
    const car *p=&r->cars[i];
    float wanted=clamp(-curvature(r,p->s+30)*90,-1.7f,1.7f)+(i%2?.8f:-.8f);
    for (int k=0;!r->trial && k<4;k++) {
        float gap=r->cars[k].s-p->s;
        if (gap<=0 || gap>18 || fabsf(wanted-r->cars[k].x)>2.1f) continue;
        wanted=r->cars[k].x<=0?r->cars[k].x+2.6f:r->cars[k].x-2.6f;
    }
    return clamp(wanted,-3.3f,3.3f);
}

unsigned race_pilot(const race *r)
{
    const car *p=&r->cars[0];
    float delta=lane(r,0)-p->x-.21f*p->lateral;
    unsigned keys=delta>.12f?RIGHT:delta<-.12f?LEFT:0;
    float bend=fabsf(curvature(r,p->s+32));
    return keys|(bend>.015f && p->v>33?BRAKE:GO);
}

#include "ghost.inc"

// Single active race. 15 s circular camera tape sampled every 50 ms.
// No physics, input replay or ghost writes during playback.
enum { TAPE=300 };
typedef struct { float s; int8_t x,steer; uint8_t speed,brake; } camera_sample;
static camera_sample tape[TAPE];
static unsigned head;

void race_tick(race *r,unsigned keys,unsigned pressed)
{
    if (r->replay) {
        if (pressed&256) r->angle^=1;
        if ((pressed&(128|PAUSE)) || ++r->playhead>=5*(r->filmed-1)) r->replay=false;
        return;
    }
    if ((pressed&128) && r->filmed>1) {
        r->replay=true;r->playhead=0;r->angle=0;
        return;
    }
    if (pressed&GUIDE) r->guide=!r->guide;
    if (r->mode==READY || r->mode==FINISHED) {
        if (r->mode==READY && (pressed&(GO|BRAKE))) {
            r->model=(r->model+(pressed&GO?1:2))%3;
            r->showcase=240;
        } else if (r->showcase) r->showcase--;
        if (r->finish_view) r->finish_view--;
        if ((pressed&TRIAL) && r->ghosts) {
            r->trial=!r->trial;
            // Reset the grid without changing course or starting the race.
            pressed=TRIAL;
        }
        if ((pressed&(LEFT|RIGHT|PAUSE)) || ((pressed&TRIAL) && r->ghosts)) {
            bool change=!(pressed&(PAUSE|TRIAL));
            unsigned track=change?(r->course+(pressed&LEFT?COURSES-1:1))%COURSES:r->course;
            unsigned records[COURSES];
            memcpy(records,r->records,sizeof records);
            records[r->course]=r->record;
            ghost_bank *bank=r->ghosts;
            bool trial=r->trial,guide=r->guide;
            unsigned detail=r->detail,model=r->model;
            race_init(r);
            r->detail=detail;r->model=model;
            r->ghosts=bank;
            r->trial=trial;
            r->guide=guide;
            if (trial) begin_lap(r);
            r->course=track;
            memcpy(r->records,records,sizeof records);
            r->record=records[track];
            if (pressed&PAUSE) {r->mode=COUNTDOWN;r->countdown=300;}
        }
        return;
    }
    if ((pressed&PAUSE) && r->mode!=COUNTDOWN) {
        if (r->mode==PAUSED) r->mode=RACING;
        else if (r->mode==RACING) r->mode=PAUSED;
        return;
    }
    if (r->mode==COUNTDOWN && (pressed&PAUSE)) r->countdown=1;
    if (r->mode==COUNTDOWN && !--r->countdown) r->mode=RACING;
    if (r->mode!=RACING) return;
    r->elapsed++;
    if (r->impact) r->impact--;
    if (r->lock) r->lock--;
    if (r->skid) r->skid--;
    car *p=r->cars;
    if ((pressed&RESET_CAR) || p->stuck>220) {
        p->x=p->lateral=p->v=p->stuck=0;
        r->recoveries++;
    }
    float steer=(!!(keys&RIGHT)-!!(keys&LEFT));
    r->steer+=.13f*(steer-r->steer);
    float bend=curvature(r,p->s);
    float side=r->steer*fminf(9.4f,1.4f+.32f*p->v)-bend*p->v*p->v*.18f;
    float accel=keys&BRAKE?-24:keys&GO?13.5f:-1.6f;
    bool dirt=fabsf(p->x)>4.8f;
    r->braking=!!(keys&BRAKE);
    r->follow+=.09f*(p->x-r->follow);
    r->load+=.08f*(accel/24.f-r->load);
    r->pitch+=.06f*(clamp(ground(r,p->s+12)-ground(r,p->s),-1,1)-r->pitch);
    for (unsigned j=0;j<16;j++) if (r->rubber[j].age) r->rubber[j].age--;
    for (unsigned j=0;j<24;j++) if (r->spray[j].age) r->spray[j].age--;
    if (r->skid && !(r->elapsed%3)) {
        unsigned n=r->marks++%16;
        r->rubber[n].x=p->x;r->rubber[n].s=p->s;r->rubber[n].age=48;
    }
    if ((r->impact || dirt || r->skid) && p->v>3 && !(r->elapsed&1)) {
        unsigned n=r->drops++%24;
        r->spray[n].x=p->x+(n&1?.88f:-.88f);r->spray[n].s=p->s;
        r->spray[n].kind=r->impact?2:dirt?1:0;
        r->spray[n].age=48;
    }
    p->v=clamp(p->v+.01f*(accel-.0036f*p->v*p->v-(dirt?.65f*p->v:0)),0,59);
    p->lateral+=(dirt?.025f:.058f)*(side-p->lateral);
    if ((keys&BRAKE && p->v>22) || (fabsf(side)>8 && p->v>40)) r->skid=8;
    int count=r->trial?1:4;
    for (int i=1;i<count;i++) {
        car *a=&r->cars[i];
        float target=48+i*1.6f-1170*fabsf(curvature(r,a->s+27));
        a->v+=clamp(target-a->v,-.19f,.096f+i*.006f);
        a->lateral+=.07f*(clamp(2*(lane(r,i)-a->x),-5,5)-a->lateral);
    }
    for (int i=0;i<count;i++) {
        car *a=&r->cars[i];
        a->x+=a->lateral*.01f;
        a->s+=a->v*.01f;
        if (fabsf(a->x)>5.85f) {
            a->lateral=a->x>0?-4:4;
            a->x=clamp(a->x,-5.78f,5.78f);
            a->v*=.62f;
            if (!i) {r->wall_hits++;r->impact=22;}
        }
        a->stuck=(fabsf(a->x)>5.3f && a->v<3)?a->stuck+1:0;
        for (int j=0;j<i;j++) {
            car *b=&r->cars[j];
            float dx=a->x-b->x, gap=a->s-b->s;
            if (fabsf(dx)>=1.84f || fabsf(gap)>=3.8f) continue;
            float push=copysignf((1.85f-fabsf(dx))*.5f,dx);
            a->x+=push;b->x-=push;
            a->lateral=copysignf(3,push);
            b->lateral=-a->lateral;
            if (!j && !r->lock) {
                r->contacts++;r->lock=45;r->impact=15;
                if (gap>0) b->v*=.86f;
            }
        }
        unsigned next=a->checkpoint+1;
        if (a->s>=next*(TRACK/4) && a->s<next*(TRACK/4)+1)
            a->checkpoint=next;
    }
    for (int j=1;j<count;j++) {
        float z=r->cars[j].s-p->s+4.75f;
        unsigned level=r->lod[j];
        static const float limits[]={16,32,49};
        if (level<3 && z>limits[level]*1.075f) level++;
        else if (level && z<limits[level-1]*.925f) level--;
        r->lod[j]=level;
    }
    if (r->elapsed%5==1) {
        tape[head]=(camera_sample){p->s,(int8_t)(p->x*16),(int8_t)(r->steer*120),
                                   (uint8_t)(p->v*4),r->braking};
        head=(head+1)%TAPE;
        if (r->filmed<TAPE) r->filmed++;
    }
    unsigned pos=1;
    if (r->trial) record_mark(r);
    for (int i=1;i<count;i++) pos+=r->cars[i].s>p->s;
    if (!r->trial && pos<r->position) r->passes+=r->position-pos;
    r->position=pos;
    if (p->checkpoint>=4*r->lap) {
        unsigned lap=r->elapsed-r->lap_start;
        r->lap_start=r->elapsed;
        if (!r->best || lap<r->best) r->best=lap;
        if (r->trial) {
            ghost_bank *bank=r->ghosts;
            ghost_lap *best=&bank->best[r->course];
            if (bank->next==MARKS && (!best->at[MARKS-1] || lap<best->at[MARKS-1]))
                *best=bank->live;
            begin_lap(r);
        } else if (!r->record || lap<r->record) r->record=lap;
        if (r->lap==LAPS) {r->mode=FINISHED;r->finish_view=170;}
        else r->lap++;
    }
}

#include "track.inc"
#endif
