// Local X points right, Z forward. Positive yaw rotates right. All distances
// use metres and the solver runs at a fixed 10 ms independent of display rate.
#include <stdio.h>
#include <stdlib.h>
typedef struct {
    int16_t x,z,h,yaw;
    int8_t sn,cs;
    uint8_t width,surface;
    int8_t bend,bank;
} station;
typedef struct { uint16_t at; uint8_t severity; int8_t dir; } rally_note;
typedef struct { const station *points; const rally_note *notes; int metres; } stage;
#include "gpu_road_art.inc"
enum { GRAVEL,TARMAC,SNOW,WOOD,MUD,ICE,GRASS,DITCH };
enum { SINGLE,CHAMPIONSHIP,PROVING };
static const float friction[]={.83f,1.14f,.57f,.78f,.51f,.31f,.49f,.39f};
typedef struct { float mass,front,rear,height,inertia,radius,torque,bias,split; } spec;
static const spec garage[]={
    {1240,1.14f,1.39f,.53f,1830,.316f,356,.62f,.48f},
    {1030,1.00f,1.42f,.51f,1490,.302f,267,.66f,1},
    {1740,1.43f,1.46f,.52f,2920,.336f,505,.61f,0}
};
static const float ratio[]={-12.5f,13.2f,9.3f,6.9f,5.3f,4.2f,3.55f};
static int length(const race *r) { return r->kind==PROVING?600:stages[r->course].metres; }
static float mixf(float a,float b,float f) {return a+f*(b-a);}
static float wrap(float x) {
    while (x>3.14159265f) x-=6.28318531f;
    while (x< -3.14159265f) x+=6.28318531f;
    return x;
}
typedef struct {float x,z,y,yaw,width,bank,k,slope;unsigned surface;} patch;
static patch road_at(const race *r,float d)
{
    const stage *t=stages+r->course;
    int j=(int)clamp(d*.25f,0,t->metres/4-1);
    const station *a=t->points+j,*b=a+1;
    float f=clamp(d*.25f-j,0,1);
    return (patch){mixf(a->x,b->x,f)*.1f,mixf(a->z,b->z,f)*.1f,mixf(a->h,b->h,d<0?d*.25f:f)*.01f,
        mixf(a->yaw,b->yaw,f)*.001f,mixf(a->width,b->width,f)*.02f,mixf(a->bank,b->bank,f)*.001f,
        mixf(a->bend,b->bend,f)/1800.f,(b->h-a->h)*.0025f,a->surface};
}
// Search neighbouring segments only. A parallel leg of a switchback can
// be closer in world coordinates without being the next legal segment.
static patch locate(race *r)
{
    const stage *t=stages+r->course;
    float best=1e12f,s=0;
    int id=r->segment;
    for (int j=id-2;j<=id+2;j++) {
        if (j<0 || j>=t->metres/4) continue;
        const station *a=t->points+j;
        float dx=(a[1].x-a->x)*.1f,dz=(a[1].z-a->z)*.1f;
        float x=r->car.x-a->x*.1f,z=r->car.z-a->z*.1f;
        float u=clamp((x*dx+z*dz)/(dx*dx+dz*dz),0,1);
        x-=dx*u;z-=dz*u;
        float d=x*x+z*z;
        if (d<best) {best=d;s=(j+u)*4;r->segment=j;}
    }
    patch a=road_at(r,s);
    r->cars[0].s=s;
    r->cars[0].x=(r->car.x-a.x)*gpu_cos(a.yaw)-(r->car.z-a.z)*gpu_sin(a.yaw);
    r->track_yaw=a.yaw;r->width=a.width;r->camber=a.bank;r->local_y=a.y;
    return a;
}
static void reset_slide(race *r)
{
    r->slide_ticks=0;
    r->slip_degrees=0;
    r->rear_spin=0;
}
static void spawn(race *r,float s)
{
    patch a=road_at(r,s);
    unsigned damage=r->car.damage;
    r->car=(vehicle_state){.x=a.x,.z=a.z,.y=a.y,.yaw=a.yaw,.gear=1,.rpm=950,.tilt=a.slope,.bank=a.bank,.damage=damage};
    reset_slide(r);
    r->segment=(int)s/4;r->camera_yaw=a.yaw;
    r->cars[0].v=r->cars[0].lateral=0;
    locate(r);
}
static float approach(float a,float b,float amount) {return a+clamp(b-a,-amount,amount);}
static unsigned terrain(const race *r,patch a,float x)
{
    if (fabsf(x)<=a.width) return a.surface;
    if (fabsf(x)>a.width+1.6f) return DITCH;
    return r->course==2?SNOW:r->course?GRAVEL:GRASS;
}
static void drivetrain(race *r,unsigned keys,unsigned press)
{
    vehicle_state *v=&r->car;
    const spec *m=garage+r->model;
    int turn=!!(keys&RIGHT)-!!(keys&LEFT);
    float lock=.59f/(1+.0016f*v->u*v->u);
    bool catching=r->drift && turn*v->v>0 && fabsf(v->v)>1;
    float slew=turn*v->rack<0?.042f:turn?(catching?.026f:.015f):.025f;
    v->rack=approach(v->rack,turn*(r->direct?.59f:lock),slew);
    if (!r->manual) {
        if ((keys&BRAKE) && fabsf(v->u)<.32f && v->gear>0) {
            if (++v->reverse>=38) v->gear=-1;
        } else v->reverse=0;
        if ((keys&GO) && v->gear<0 && v->u>-.4f) v->gear=1;
    }
    bool rev=v->gear<0;
    v->gas=approach(v->gas,!!(keys&(!r->manual && rev?BRAKE:GO)),r->drift && !rev?.04f:.065f);
    v->pedal=approach(v->pedal,!!(keys&(!r->manual && rev?GO:BRAKE)),.09f);
    float wheel=0;
    for (int i=0;i<4;i++) wheel+=v->wheel[i].omega*.5f*(i<2?m->split:1-m->split);
    float rpm=fabsf(wheel*ratio[rev?0:v->gear]*9.5493f);
    v->rpm=clamp(mixf(v->rpm,fmaxf(950+v->gas*1550,rpm),.18f),900,8200);
    if (v->shift) v->shift--;
    else {
        int g=v->gear;
        if (r->manual) {
            if ((press&256) && (g>0 || v->u>-.5f)) g=g<0?1:g<6?g+1:g;
            if (press&128) g=g>1?g-1:fabsf(v->u)<.5f?-1:g;
        } else if (g>0) {
            // In drift mode use road speed to distinguish a spinning
            // rear axle from a genuine upshift. Let the rev limiter work.
            bool spin=r->drift && v->u*ratio[g]*9.5493f/m->radius<6300;
            if (g<6 && v->rpm>6850 && v->u>10 && !spin) g++;
            else if (g>1 && v->rpm<3100) g--;
        }
        if (g>v->gear && v->gear>0) r->flare=12;
        if (v->gear!=g) {v->gear=g;v->shift=13;}
    }
}
static void dynamics(race *r,unsigned keys,unsigned press)
{
    vehicle_state *v=&r->car;
    const spec *m=garage+r->model;
    car *p=r->cars;
    patch a=locate(r);
    drivetrain(r,keys,press);
    float slip_yaw=wrap(v->yaw-a.yaw),sn=gpu_sin(slip_yaw),cs=gpu_cos(slip_yaw);
    float rack=v->rack+v->damage*.00013f,rs=gpu_sin(rack),rc=gpu_cos(rack);
    float base=m->mass*9.81f,wb=m->front+m->rear;
    float torque=m->torque*(1-.000000026f*(v->rpm-4300)*(v->rpm-4300));
    float drive=(v->rpm>7460 || v->shift?0:v->gas)*torque*(1-v->damage*.004f);
    if (v->rpm>1600) drive-=(1-v->gas)*32;
    if (r->tc && !r->drift && fabsf(v->u)<5) drive=fminf(drive,140+fabsf(v->u)*35);
    drive*=ratio[v->gear<0?0:v->gear]*.91f;
    float ground=a.y-a.bank*p->x;
    float fx=0,fy=0,moment=0,vertical=0;
    float speed=fabsf(v->u),mu=0;
    // A power-sensitive limited-slip clutch transfers torque away from
    // the faster rear wheel. Compute both sides from the same tick.
    float clutch=0;
    if(r->drift) {
        float slip=.5f*(v->wheel[2].slip+v->wheel[3].slip);
        float spin=clamp((slip-.06f)*5,0,1)*clamp((v->u-3)*.25f,0,1);
        r->rear_spin=mixf(r->rear_spin,spin,.15f);
    }
    if(r->drift && v->gear>0 && !(keys&HANDBRAKE)) {
        float limit=60+940*v->gas;
        clutch=clamp((v->wheel[2].omega-v->wheel[3].omega)*55,-limit,limit);
    }
    unsigned slides=0;
    for (int i=0;i<4;i++) {
        tyre *w=v->wheel+i;
        float side=i&1?1:-1,wx=.77f*side,wz=i<2?m->front:-m->rear;
        float station_d=p->s+wz*cs-wx*sn,offset=p->x+wx*cs+wz*sn;
        patch b=road_at(r,station_d);
        w->surface=terrain(r,b,offset);
        float grip=friction[w->surface];mu+=grip;
        float contact=b.y-offset*b.bank;
        if (w->surface==DITCH) contact-=.12f;
        float travel=contact-v->y-wz*v->tilt+wx*v->bank;
        w->travel=clamp(travel,-.15f,.16f);
        float share=(i<2?m->rear:m->front)/wb;
        float load=base*.5f*share+m->mass*m->height*((i<2?-1:1)*v->ax/(2*wb)-side*share*v->ay/1.54f);
        float relative=v->vy-b.slope*(v->u*cs-v->v*sn);
        load+=m->mass*(travel*39-relative*3.1f);
        w->normal=travel<-.15f?0:clamp(load,0,base*.85f);
        vertical+=w->normal;
        float c=i<2?rc:1,s=i<2?rs:0;
        float forward=v->u-wx*v->rate,right=v->v+wz*v->rate;
        float u=forward*c+right*s,y=right*c-forward*s;
        float denom=fmaxf(2.5f,fabsf(u)),cap=grip*w->normal;
        float brake=v->pedal*(i<2?m->bias:1-m->bias)*3100;
        float motor=.5f*drive*(i<2?m->split:1-m->split);
        if (r->abs_on && speed>3 && w->slip*u<-.15f*speed) brake*=.16f;
        if (r->tc && !r->drift && w->slip>.18f && speed>2) motor*=.25f;
        if (i>=2) motor+=(i==2?-clutch:clutch);
        if (i>=2 && (keys&HANDBRAKE)) {brake=4600;motor=0;}
        // Semi-implicit tyre stiffness couples tread speed to the vehicle at
        // low speed. Brake torque can stop the wheel but cannot reverse it.
        float dw=.01f/1.35f;
        float free=approach(w->omega+motor*dw,0,brake*dw);
        float stiffness=cap*11/denom;
        float f=(free*m->radius-u)*stiffness/(1+stiffness*m->radius*m->radius*dw);
        w->angle=y/denom;
        float lateral=-cap*w->angle*(i<2?8:11);
        // Under power, rear tyres beyond peak slip have less lateral
        // authority. The tread-speed solver restores grip as the driver lifts.
        if(r->drift && i>=2) lateral*=1-.90f*r->rear_spin;
        float mag2=f*f+lateral*lateral;
        if (mag2>cap*cap && cap>0) {
            float scale=cap/sqrtf(mag2);
            float fall=1-(1-scale)*(w->surface==TARMAC?.22f:.11f);
            lateral*=scale*fall;f*=scale*fall;
            slides++;
        }
        w->omega=clamp(approach(w->omega+(motor-f*m->radius)*dw,0,brake*dw),-215,215);
        w->slip=(w->omega*m->radius-u)/denom;
        float z=f*c-lateral*s,x=lateral*c+f*s;
        fx+=z;fy+=x;moment+=x*wz-z*wx;
    }
    r->grip=mu*.25f;
    float ax=fx/m->mass-9.81f*(a.slope*cs-a.bank*sn)-.00044f*v->u*speed;
    float ay=fy/m->mass+9.81f*(a.bank*cs+a.slope*sn);
    v->ax=mixf(v->ax,ax,.18f);v->ay=mixf(v->ay,ay,.18f);
    v->rate=clamp(v->rate+.01f*(moment/m->inertia-(vertical>0?1.15f:0)*v->rate),-4,4);
    float u=v->u;
    v->u+=.01f*(ax+v->v*v->rate);
    v->v+=.01f*(ay-u*v->rate);
    v->u=approach(v->u,0,.002f+(fabsf(p->x)>a.width?.022f:0));
    if (speed<.4f && v->pedal>.1f) v->u=approach(v->u,0,.05f);
    v->yaw=wrap(v->yaw+.01f*v->rate);
    float sin_y=gpu_sin(v->yaw),cos_y=gpu_cos(v->yaw);
    v->x+=.01f*(v->u*sin_y+v->v*cos_y);
    v->z+=.01f*(v->u*cos_y-v->v*sin_y);
    v->vy+=.01f*(vertical/m->mass-9.81f);
    v->y+=.01f*v->vy;
    v->bank=mixf(v->bank,a.bank-v->ay*.002f,.085f);
    v->tilt=mixf(v->tilt,a.slope*cs+v->ax*.0015f,.09f);
    if (v->y<ground-.16f) {v->y=ground-.16f;v->vy=fmaxf(0,v->vy);}
    if (vertical<1) v->air++;
    else { if (v->air>4) {r->impact=10;v->landings++;} v->air=0; }
    r->skid=(slides>=2 && speed>4)?7:0;
    r->braking=v->pedal>.2f || (keys&HANDBRAKE);
    p->v=sqrtf(v->u*v->u+v->v*v->v);p->lateral=v->v;
    if(r->flare)r->flare--;
    if(a.surface!=TARMAC && speed>3 && r->soil<20000)
        r->soil+=a.surface==MUD?12:speed>14?2:1;
    r->steer=v->rack*2;r->load=v->ax*.04f;r->pitch=v->tilt;
    float look=v->yaw;
    if(r->drift) {
        float angle=v->u>4?atan2f(v->v,v->u):0;
        look+=.68f*clamp(angle,-.75f,.75f);
        r->slip_degrees=(int)(angle*57.29578f+(angle<0?-.5f:.5f));
    }
    r->camera_yaw=wrap(r->camera_yaw+.075f*wrap(look-r->camera_yaw));
    locate(r);
}

void race_init(race *r)
{
    memset(r,0,sizeof *r);
    r->ghost_visible=true;r->quality=2;r->guide=true;r->abs_on=true;r->tc=true;
    r->model=2;r->position=r->lap=1;
    spawn(r,0);
}

unsigned race_pilot(const race *r)
{
    const car *p=r->cars;
    const vehicle_state *v=&r->car;
    float look=clamp(4+p->v*.42f,7,24);
    patch target=road_at(r,p->s+look);
    float dx=target.x-v->x,dz=target.z-v->z;
    float sn=gpu_sin(v->yaw),cs=gpu_cos(v->yaw);
    float delta=(dx*cs-dz*sn)/look;
    float k=road_at(r,p->s+look*.48f).k;
    float wheel=5.1f*delta/look+k*(.8f+.006f*p->v*p->v)-v->rate*.028f+v->v*.018f;
    if (p->s>length(r)-look) wheel=wrap(r->track_yaw-v->yaw)*.4f;
    float goal=r->course==2?23:32;
    for (int j=0;j<=120;j+=4) {
        patch a=road_at(r,p->s+j);
        float speed2=friction[a.surface]*4.7f/fmaxf(.001f,fabsf(a.k));
        goal=fminf(goal,sqrtf(speed2+(r->course==2?4.f:6.f)*fmaxf(0,j-14)));
    }
    if (!r->course && p->s>216 && p->s<320) goal=fminf(goal,18);
    unsigned output=p->v<goal?GO:p->v>goal+1?BRAKE:0;
    if (wheel>v->rack+.003f) output|=RIGHT;
    if (wheel<v->rack-.003f) output|=LEFT;
    return output;
}


enum { TAPE=300 };
typedef struct {
    uint16_t s;
    int16_t offset,yaw,y,bank;
    int8_t rack,tilt;
    uint8_t velocity,brake,air,pad;
} sample;
static sample tape[TAPE];
static unsigned head;

static void record_pose(race *r)
{
    vehicle_state *v=&r->car;
    car *p=r->cars;
    tape[head]=(sample){(uint16_t)(p->s*20),(int16_t)(p->x*100),
        (int16_t)(v->yaw*1000),(int16_t)(v->y*100),(int16_t)(v->bank*1000),
        (int8_t)(v->rack*100),(int8_t)clamp(v->tilt*200,-127,127),
        (uint8_t)clamp(p->v*4,0,255),r->braking,!!v->air,0};
    for(int i=0;i<4;i++)
        tape[head].pad|=(unsigned)clamp(v->wheel[i].travel*12+1.5f,0,3)<<(2*i);
    head=(head+1)%TAPE;
    if (r->filmed<TAPE) r->filmed++;
}

static void playback(race *r)
{
    unsigned i=(head+TAPE-r->filmed+r->playhead/5)%TAPE;
    sample a=tape[i],b=tape[(i+1)%TAPE];
    float f=r->playhead%5*.2f;
    float s=mixf(a.s,b.s,f)*.05f;
    patch t=road_at(r,s);
    float x=mixf(a.offset,b.offset,f)*.01f;
    vehicle_state *v=&r->car;
    r->camera_yaw=t.yaw;
    v->x=t.x+x*gpu_cos(t.yaw);v->z=t.z-x*gpu_sin(t.yaw);
    v->y=mixf(a.y,b.y,f)*.01f;
    v->yaw=a.yaw*.001f+f*wrap((b.yaw-a.yaw)*.001f);
    v->rack=a.rack*.01f;v->bank=a.bank*.001f;v->tilt=a.tilt*.005f;v->air=a.air;
    for(int k=0;k<4;k++)v->wheel[k].travel=(((a.pad>>(k*2))&3)-1)/12.f;
    r->braking=a.brake;r->mode=RACING;r->impact=0;
    r->track_yaw=t.yaw;r->local_y=t.y;r->camber=t.bank;
    r->cars[0]=(car){.s=s,.x=x,.v=a.velocity*.25f};
}

static unsigned rally_time(const race *r) {return 10*r->elapsed+r->penalty;}
static void start_stage(race *r)
{
    r->cars[0]=(car){0};
    r->soil=r->flare=0;r->broken_sign=0;r->service=~0u;r->mode=COUNTDOWN;r->countdown=300;
    r->showcase=r->impact=r->skid=r->cue=r->note=r->split_age=0;
    r->elapsed=r->penalty=r->filmed=r->finish_ms=r->sequence=r->gate=r->launch=0;
    r->missed=false;r->recoveries=r->contacts=r->wall_hits=r->lock=0;
    memset(r->rubber,0,sizeof r->rubber);memset(r->spray,0,sizeof r->spray);
    if (r->ghosts) {
        memset(&r->ghosts->live,0,sizeof r->ghosts->live);
        r->ghosts->next=1;
        r->record=r->ghosts->times[r->course][r->model];
    }
    spawn(r,0);
}
// Only used by the PC stage inspector and USB snapshot fixtures.
void rally_inspect(race *r,unsigned metres)
{
    start_stage(r);
    int d=(int)clamp(metres,0,length(r)-2);
    spawn(r,d);r->gate=d/100;r->mode=RACING;
    r->elapsed=d*6;
    while(stages[r->course].notes[r->note].at<d) r->note++;
}
static void recover(race *r)
{
    spawn(r,fmaxf(0,(int)r->gate*100-4));
    r->missed=false;r->recoveries++;r->penalty+=5000;r->lock=45;
}
// Spaced trees, barriers and rock faces use the same positions as their
// visible counterparts. Crossing tests cover the interval between ticks.
static float boundary(unsigned course,int metres,int side)
{
    if (course==0 && metres>=576 && metres<632) return 2.85f;
    if (course==1 && side<0) return 4.65f;
    if (course==2) return 5.4f;
    return 7.5f;
}
static void collisions(race *r,float before)
{
    vehicle_state *v=&r->car;car *p=r->cars;
    int side=p->x<0?-1:1;
    float a=wrap(v->yaw-r->track_yaw),cs=gpu_cos(a),sn=gpu_sin(a);
    float edge=boundary(r->course,(int)p->s,side);
    float reach=.91f*fabsf(cs)+1.85f*fabsf(sn);
    int post=((int)p->s+6)/12*12;
    bool tree=post>0 && fabsf(p->s-post)<2.2f+fabsf(before-p->s);
    int marker=((int)p->s+10)/20*20;
    if(marker>0 && marker%12 && edge>6 && fabsf(p->s-marker)<1.9f &&
       fabsf(fabsf(p->x)-r->width-.25f)<reach && r->broken_sign!=(unsigned)marker) {
        r->broken_sign=marker;r->contacts++;r->impact=5;
    }
    if (tree && edge>6) edge=r->width+2.25f;
    if (fabsf(p->x)+reach>edge) {
        float speed=(v->v*cs+v->u*sn)*side;
        float hit=fmaxf(speed,0);
        if (tree && edge>5 && fabsf(p->x)>edge-.94f) hit=fmaxf(hit,fabsf(v->u)*.67f);
        float shift=(fabsf(p->x)+reach-edge+.02f)*side;
        v->x-=shift*gpu_cos(r->track_yaw);v->z+=shift*gpu_sin(r->track_yaw);
        v->u-=side*sn*fmaxf(0,speed)*1.13f;
        v->v-=side*cs*fmaxf(0,speed)*1.13f;
        if (!r->lock && hit>.5f) {
            v->u*=clamp(1-hit*.03f,.25f,.99f);
            v->rate-=side*clamp(hit*.08f,0,1.1f);
            v->damage=(unsigned)fminf(100,v->damage+hit*1.35f);
            r->wall_hits++;r->impact=20;r->lock=28;
        }
        locate(r);
    }
    patch start=road_at(r,0);
    if (p->s==0 && (v->x-start.x)*(v->x-start.x)+(v->z-start.z)*(v->z-start.z)>81)
        recover(r);
}
static void update_clock(race *r,float before)
{
    car *p=r->cars;
    int len=length(r);
    unsigned ms=rally_time(r);
    ghost_bank *bank=r->ghosts;
    if (bank && r->kind!=PROVING && bank->next<MARKS-1 && p->s>=8*bank->next) {
        unsigned n=bank->next++;
        bank->live.at[n]=ms;
        bank->live.x[n]=(int8_t)clamp(p->x*16,-127,127);
    }
    int gate=(r->gate+1)*100;
    if (before<gate && p->s>=gate) {
        if (fabsf(p->x)>r->width+1.25f) {r->missed=true;return;}
        r->missed=false;r->gate++;p->checkpoint=r->gate;
        if (gate<len && gate%(len/3/100*100)==0 && r->sequence<2) {
            unsigned k=r->sequence++;
            r->markers[k]=ms;r->split_age=250;r->split=ms;
            unsigned old=bank?bank->splits[r->course][r->model][k]:0;
            r->delta=old?(int)ms-(int)old:0;
        }
        if (gate==len) {
            float over=0;
            if (len==stages[r->course].metres) {
                patch a=road_at(r,len);
                over=fmaxf(0,(r->car.x-a.x)*gpu_sin(a.yaw)+(r->car.z-a.z)*gpu_cos(a.yaw));
            }
            float f=clamp((len-before)/(p->s+over-before),0,1);
            r->finish_ms=ms-10+(unsigned)(f*10+.5f);r->mode=FINISHED;
            r->stage_ms[r->course]=r->finish_ms;
            r->event_ms+=r->finish_ms;
            r->markers[2]=r->finish_ms;
            if (bank && r->kind!=PROVING && (!r->record || r->finish_ms<r->record)) {
                r->record=bank->times[r->course][r->model]=r->finish_ms;
                memcpy(bank->splits[r->course][r->model],r->markers,sizeof r->markers);
                bank->best[r->course]=bank->live;
                bank->best[r->course].at[MARKS-1]=r->finish_ms;
                bank->model[r->course]=r->model;
            }
        }
    }
    if (p->s>gate+1) r->missed=true;
}

void race_tick(race *r,unsigned keys,unsigned pressed)
{
    if (r->replay) {
        if (pressed&256) r->angle^=1;
        if ((pressed&(128|PAUSE)) || ++r->playhead>=5*(r->filmed-1)) r->replay=false;
        return;
    }
    if ((pressed&128) && r->filmed>1 && (r->mode==FINISHED || r->mode==PAUSED || !r->manual)) {
        r->replay=true;r->playhead=r->angle=0;return;
    }
    if (r->mode==READY) {
        if (pressed&TRIAL) {r->kind=(r->kind+1)%3;r->trial=r->kind==CHAMPIONSHIP;}
        if (pressed&(LEFT|RIGHT)) r->course=(r->course+(pressed&LEFT?2:1))%3;
        if (r->kind!=SINGLE) r->course=0;
        if (pressed&(GO|BRAKE)) {
            r->drift=false;
            reset_slide(r);
            r->model=(r->model+(pressed&GO?1:2))%3;
            r->showcase=180;
        }
        if (r->showcase) r->showcase--;
        if (pressed&CAM) r->manual^=1;
        if (pressed&PAUSE) {
            r->event_ms=0;r->repairs=2;r->car.damage=0;
            start_stage(r);
        }
        return;
    }
    if (r->mode==FINISHED) {
        if (pressed&PAUSE) {
            if (r->kind==CHAMPIONSHIP && r->course<2) {
                r->course++;start_stage(r);
            } else {r->mode=READY;r->filmed=0;}
        } else if ((pressed&GO) && r->kind==CHAMPIONSHIP && r->course<2 && r->repairs && r->car.damage) {
            r->repairs--;r->car.damage=r->car.damage>40?r->car.damage-40:0;
        } else if (pressed&TRIAL) {r->mode=READY;r->filmed=0;}
        return;
    }
    if (r->mode==PAUSED) {
        if (pressed&PAUSE) r->mode=RACING;
        if (pressed&RIGHT) r->direct=!r->direct;
        if (pressed&GO) r->abs_on=!r->abs_on;
        if ((pressed&LEFT) && r->model==2) {
            r->drift=!r->drift;
            reset_slide(r);
        }
        if (pressed&BRAKE) {
            r->tc=r->drift || !r->tc;
            r->drift=false;reset_slide(r);
        }
        if (pressed&CAM) r->manual^=1;
        if (pressed&TRIAL) {r->mode=READY;r->filmed=0;}
        if (pressed&NOTES) r->ghost_visible=!r->ghost_visible;
        return;
    }
    if (r->mode==COUNTDOWN) {
        if (pressed&PAUSE) r->countdown=1;
        if ((pressed&GO) && r->countdown>30 && !r->launch) {r->penalty=3000;r->launch=1;}
        if (--r->countdown) return;
        r->mode=RACING;
    } else if (pressed&PAUSE) {r->mode=PAUSED;return;}
    if (pressed&CAM) r->camera=(r->camera+1)%4;
    if (pressed&NOTES) r->guide=!r->guide;
    if (r->lock) r->lock--;
    if (r->impact) r->impact--;
    if (r->cue) r->cue--;
    if (r->split_age) r->split_age--;
    r->elapsed++;
    if (pressed&RESET_CAR) recover(r);
    float old=r->cars[0].s;
    dynamics(r,keys,pressed);
    collisions(r,old);
    if(r->drift) {
        vehicle_state *v=&r->car;
        int angle=abs(r->slip_degrees);
        bool sliding=v->u>5 && !r->lock && !v->air && !r->impact &&
            v->wheel[2].normal+v->wheel[3].normal>0 &&
            angle>=(r->slide_ticks?5:8) && angle<60 &&
            fabsf(v->wheel[2].angle+v->wheel[3].angle)>.24f;
        r->slide_ticks=sliding?r->slide_ticks+1:0;
        if(sliding)r->skid=7;
    }
    car *p=r->cars;
    if (r->elapsed%5==1) record_pose(r);
    for (int i=0;i<16;i++) if(r->rubber[i].age)r->rubber[i].age--;
    if (r->skid && r->elapsed%4==0) {
        unsigned n=r->marks++%16;
        r->rubber[n].x=p->x;r->rubber[n].s=p->s;r->rubber[n].age=48;
    }
    const rally_note *notes=stages[r->course].notes;
    if (p->s>=notes[r->note].at+4) {r->note++;r->cue=0;}
    const rally_note *next=notes+r->note;
    float distance=next->at-p->s;
    if (r->guide && r->note!=r->service && distance<=fmaxf(32,p->v*(3.3f-5*r->car.tilt+fmaxf(0,.82f-r->grip)*2))) {
        r->cue=18;r->service=r->note;
    }
    update_clock(r,old);
}

#include "rally_view.inc"
