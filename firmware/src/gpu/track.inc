// Chase-camera projection. The road is a strip of cross sections with
// a screen-space span for each visible row. Cars use the same camera.
#include <stdio.h>
#include <stdlib.h>
#include "gpu_road_art.inc"
typedef struct { float x,w,at; } road_line;
static struct {
    road_line rows[240];
    int skyline,drift,delta;
    float lens,horizon;
    char split[16];
    int direction,route[22];
    bool brake;
    char approach[12];
    char speed[8],lap[12],position[8],time[16],best[18],count[4];
} road;

static void clock_text(char *dst,unsigned ticks)
{
    snprintf(dst,16,"%u:%02u.%02u",ticks/6000,ticks/100%60,ticks%100);
}

// Reserve an otherwise unused RGB565 sky color for the Arcade compositor.
// The FPGA still depth-tests all near objects. Both RGB and indexed rows
// take this pass after comparison and before panel DMA, including snapshots.
#include "hero.inc"
enum { SKY_KEY=0xf81e };
static void composite(const scene *s,uint16_t *pixels,unsigned y)
{
    hero_row(pixels,y);
    if (y<24 || y>=105 || !road.skyline) return;
    const race *r=s->user;
    const uint16_t *strip=panorama[r->course];
    int dy=(int)y-49;
    unsigned base=r->course==2?tint(0xeeff,0x4cde,y*32/106):r->course?tint(0xff70,0x04be,y*32/106):tint(0xb193,0x0846,y*32/119);
    unsigned offset=(unsigned)(road.drift/2+512);
    for (unsigned x=0;x<320;x++) if (pixels[x]==SKY_KEY) {
        unsigned u=(x+offset)&511;
        unsigned n=dy<0?0:(strip[16+dy*128+(u>>2)]>>(4*(u&3)))&15;
        pixels[x]=n?strip[n]:base;
    }
}

static void horizon(scene *s,packet *p,int y)
{
    const race *r=s->user;
    if (!road.skyline || y<24 || y>=105) return;
    // The distant sun and stars remain behind the rolling skyline.
    int dy=y-49,dx=dy*dy;
    if (dx<529 && (r->course || dy<0 || dy%5<3)) {
        int x=r->course?72:213,w=(int)sqrtf(529-dx);
        bar(s,p,x-w,x+w+1,1,r->course?0xfffc:tint(0xff47,0xf86e,(23-dy)*32/46));
    }
    if (r->course) {
        if (y==32 || y==33 || y==38) {
            int x=210+(road.drift/3)%80;
            bar(s,p,x-(y==38?45:13),x+38,2,0xd7bf);
        }
    } else {
        for (int i=0;i<3 && y<64;i++) {
            unsigned seed=(unsigned)(y*13+i*733)*2654435761u;
            if (seed%3) continue;
            int x=(int)((seed>>12)+road.drift)%320;
            bar(s,p,x,x+1+(int)(seed%5==1),1,0xacef);
        }
    }
}
static void asphalt(scene *s,packet *p,int y)
{
    road_line line=road.rows[y];
    int x=line.x,w=line.w,d=line.at;
    if (!w) return;
    // A bank changes the left and right intersections with the scanline.
    // Approximate the cross-slope with two strips meeting on the centre.
    float grade=curvature(s->user,line.at)*3.f;
    int a=x-(int)(line.w/(1+grade*1.67f)),b=x+(int)(line.w/(1-grade*1.67f));
    int kerb=1+w/15;
    int stripe=1+w/45;
    bool mesa=((race*)s->user)->course,park=((race*)s->user)->course==2;
    bool tunnel=!mesa && d>570 && d<810;
    if (mesa) {
        unsigned sand=park?((d/8&1)?0x6465:0x6cc7):(d/8&1)?0xfd6a:0xfe0c;
        bar(s,p,0,a,5,sand);
        bar(s,p,b,320,5,sand);
    } else if (tunnel) {
        bar(s,p,0,a,5,(d/5&1)?0x2191:0x190b);
        bar(s,p,b,320,5,(d/5&1)?0x2191:0x190b);
    }
    bar(s,p,a-3*kerb,a,6,park?0x6c85:mesa?0xe42a:0x1a75);
    bar(s,p,b,b+3*kerb,6,park?0x6c85:mesa?0xe42a:0x1a75);
    unsigned border=(d/4&1)?(mesa?0xd142:0xf94e):0xf75d;
    if (park) {
        static const uint16_t paint[]={0xcb03,0xfffc,0x147a,0xfffc};
        border=paint[(d/2)%4];
        kerb=1+w/9;
    }
    bar(s,p,a-kerb,a,7,border);
    bar(s,p,b,b+kerb,7,border);
    const race *r=s->user;
    if (!s->cheap && w>=17) {
        // One texture period across the road, one every eight metres
        // longitudinally. Evaluate at pixel centers, including clipping.
        int du=(int)(8192.f/(b-a)+.5f);
        int u=du/2;
        int v=(int)(line.at*1024);
        int pool=(int)(line.at*16)&255;
        int light=tunnel?(pool<50?1:0):w<32?3:mesa?2:1+(pool<35);
        if (d>=TRACK-3) light=2;
        int section=(int)line.at/20;
        if (!park && (section==12 || section==49) && d%20<7) light=0;
        // A bank gives the endpoints different reciprocal depths.
        // Project each subspan boundary before linear interpolation.
        unsigned page=64|((y&1)<<7)|(w>=50?0:w>=30?5:25);
        // Late afternoon patches alternate between sun and tree shade.
        int brightness=light*256+(park?((d%80>56)?-128:0):64);
        if (w>55 && fabsf(grade)>.012f) {
            int l=a,u0=0;
            float k=1.67f*grade;
            for (int j=1;j<=3;j++) {
                float f=j*(1.f/3);
                int h=a+(b-a)*j/3;
                int u1=j==3?8192:(int)(8192*f*(1-k)/(1+k-2*f*k));
                int step=(u1-u0)/(h-l);
                material_bar(s,p,l,h,8,page,u0+step/2,step,v,brightness,0);
                l=h;u0=u1;
            }
        } else {
            int step=!mesa && w>40?256/(b-a):0;
            material_bar(s,p,a,b,8,page,u,du,v,brightness,step);
        }
        if (w>40 && r->quality) {
            material_bar(s,p,0,a-3*kerb,5,3,-a*du,du,v,(mesa?6:4)*256,0);
            material_bar(s,p,b+3*kerb,320,5,2,3*kerb*du,du,v,4*256,0);
        }
    } else bar(s,p,a,b,8,mesa?0x524c:tunnel?0x10e9:0x292d);
    bar(s,p,a,a+stripe,9,park?0xd694:mesa?0xffce:0x37fb);
    bar(s,p,b-stripe,b,9,park?0xd694:mesa?0xffce:0x37fb);
    if (mesa) {
        if (!park && (d%10)<6) bar(s,p,x-stripe,x+stripe,10,0xffb3);
    } else if ((d%12)<6) {
        bar(s,p,x-(x-a)/3,x-(x-a)/3+stripe,10,0xb61a);
        bar(s,p,x+(b-x)/3,x+(b-x)/3+stripe,10,0xb61a);
    }
    if (d>=TRACK-3 && !s->cheap) {
        for (int k=-6;k<6;k++)
            bar(s,p,x+w*k/6,x+w*(k+1)/6,11,((k+d)&1)?0xffff:0x0000);
    }
}

// Preview one bend at a time. Leave steering headroom for overtakes.
// The suggested speed uses the lateral drift equation in race_tick.
// Braking distance uses 24 m/s^2 without the extra drag, plus 250 ms
// of response time. The guide never generates control input.
static void pace_note(const race *r)
{
    const car *p=r->cars;
    float bend=0;
    int start=0,peak=0;
    for (int d=0;d<=120;d+=3) {
        float k=curvature(r,p->s+d);
        if (bend && k*bend<=0) break;
        if (fabsf(k)<.004f) continue;
        if (!bend) start=d;
        if (fabsf(k)>fabsf(bend)) { bend=k;peak=d; }
    }
    road.direction=(bend>0)-(bend<0);
    road.brake=false;
    if (!bend) return;
    float target=fminf(59,sqrtf(6.4f/(.18f*fabsf(bend))));
    road.brake=p->v>target+1 && peak<=(p->v*p->v-target*target)/48+.25f*p->v;
    snprintf(road.approach,sizeof road.approach,"%3dM  %3d",start,(int)(target*3.6f+.5f));
    if (!start) memcpy(road.approach,"TURN",4);
}

static void navigator(scene *s,packet *p,int y)
{
    if (y<219 || y>233) return;
    int d=abs(226-y);
    unsigned ink=road.brake?0xfa48:0x5ff9;
    if (!road.direction) {
        caption(s,p,161,222,2,y,"STRAIGHT",ink);
        return;
    }
    for (int i=0;i<2;i++) {
        int x=125+i*10+(6-d)*road.direction;
        bar(s,p,x-2,x+3,65535,ink);
    }
    caption(s,p,157,222,2,y,road.brake?"BRAKE":road.approach,ink);
    if (road.brake) caption(s,p,217,222,2,y,road.approach+6,0xffff);
    caption(s,p,253,222,2,y,"KM/H",0xffff);
}

#include "cluster.inc"

static void race_overlay(scene *s,packet *p,int y,int front)
{
    race *r=s->user;
    if (!front) {
        if (y<s->top || y>=s->bottom) return;
        if (!s->cheap) horizon(s,p,y);
        asphalt(s,p,y);
        return;
    }
    unsigned cyan=r->course?0xff06:0x57ff,hot=r->course?0x6fff:0xfb48,white=0xffff;
    if (r->replay) {
        caption(s,p,10,7,2,y,"REPLAY",0xfac8);
        caption(s,p,110,7,2,y,r->angle?"TRACKSIDE  2":"TRACKSIDE  1",white);
        caption(s,p,28,223,2,y,"CH1 EXIT      CH2 CAMERA",cyan);
        if (y==214 || y==215) bar(s,p,0,r->playhead*320/(5*(r->filmed-1)),65535,cyan);
        return;
    }
    if (r->mode==READY) {selector(s,p,y);return;}
    if (r->battery_warning) show_low_battery(s,p,y);
    if (r->mode==PAUSED || r->mode==FINISHED) {
        const char *label=r->mode==PAUSED?"PAUSED":"FINISH";
        int start=163-(int)strlen(label)*15;
        if (y>=34 && y<90) bar(s,p,10,310,65535,0x0846);
        if (y==34 || y==89) bar(s,p,10,310,65535,hot);
        caption(s,p,start+2,49,6,y,label,0xa011);
        caption(s,p,start,46,6,y,label,white);
        if (y>=204 && y<232) bar(s,p,10,310,65535,0x0846);
        if (r->ghosts && r->mode==PAUSED) {
            if (y>=91 && y<111) bar(s,p,10,310,65535,0x0846);
            caption(s,p,42,96,2,y,"SELECT",cyan);
            caption(s,p,135,96,2,y,r->detail==2?"HALF ROWS":r->detail?"4/5 ROWS":"NATIVE",white);
        }
        if (r->filmed>1) {
            if (y>=112 && y<128) bar(s,p,10,310,65535,0x0846);
            caption(s,p,110,115,2,y,"CH1 REPLAY",hot);
        }
        if (r->mode==FINISHED) {
            if (r->trial) caption(s,p,22,207,2,y,"TRIAL",cyan);
            else {
                caption(s,p,22,207,2,y,"POS",cyan);
                caption(s,p,62,207,2,y,road.position,white);
            }
            caption(s,p,112,207,2,y,"BEST",cyan);
            caption(s,p,162,207,2,y,road.best,white);
            caption(s,p,22,220,2,y,"TIME",cyan);
            caption(s,p,72,220,2,y,road.time,white);
            caption(s,p,200,220,2,y,"OK RETRY",hot);
        } else {
            caption(s,p,76,207,2,y,r->guide?"MOVE   GUIDE   ON":"MOVE   GUIDE  OFF",white);
            caption(s,p,115,220,2,y,"OK RESUME",cyan);
        }
        return;
    }
    if (!r->battery_warning && r->rate) show_rate(s,p,8,y,r->rate,r->quality);
    else if (!r->battery_warning && r->trial)
        caption(s,p,8,7,2,y,road.split,road.delta>0?0xfaac:0x5ff9);
    else if (!r->battery_warning) {
        caption(s,p,8,7,2,y,"POS",cyan);
        caption(s,p,48,7,2,y,road.position,white);
    }
    caption(s,p,112,7,2,y,road.time,white);
    caption(s,p,231,7,2,y,"LAP",hot);
    caption(s,p,273,7,2,y,road.lap,white);
    instruments(s,p,y);
    if (r->mode==COUNTDOWN) caption(s,p,143,75,8,y,road.count,white);
    if (r->impact && y>=24 && y<213) {
        bar(s,p,0,5,65535,0xf903);
        bar(s,p,315,320,65535,0xf903);
    }
}

static void panel(scene *s,screen a,screen b,screen c,screen d,unsigned color)
{
    triangle(s,a,b,c,color,0);
    triangle(s,a,c,d,color,0);
}

// Close the tunnel with linked cross sections. Draw the strips as
// opaque geometry, preserving the opening at the far end of the bend.
static void tunnel(scene *s,float x,float y,float w,float last_x,float last_y,float last_w,int k)
{
    float z=180-k;
    float top=y-w*1.18f,other=last_y-last_w*1.18f;
    screen l={x-w*1.2f,top,z},r={x+w*1.2f,top,z};
    screen a={last_x-last_w*1.2f,other,z},b={last_x+last_w*1.2f,other,z};
    panel(s,l,r,b,a,0x1028);
    panel(s,l,a,(screen){a.x,last_y,z},(screen){l.x,y,z},0x2111);
    panel(s,r,b,(screen){b.x,last_y,z},(screen){r.x,y,z},0x212e);
    // Continuous paired light strips meet at the same projected joints
    // as the ceiling panels, with a darker outer glow.
    if (k>44 || !((race*)s->user)->quality) return;
    for (int side=-1;side<=1;side+=2) {
        for (int i=0;i<3;i++) {
            float left=side*(i==2?.59f:1.2f),right=side*(i==2?.65f:1.2f);
            float hi=i==0?.48f:i==1?.51f:0;
            float lo=i==0?.61f:i==1?.555f:0;
            float depth=z+1+i;
            panel(s,(screen){x+left*w,top+hi*w,depth},
                    (screen){last_x+left*last_w,other+hi*last_w,depth},
                    (screen){last_x+right*last_w,other+lo*last_w,depth},
                    (screen){x+right*w,top+lo*w,depth},
                    i==0?0x6155:i==1?0xfd3c:0x6fff);
        }
    }
}

// Sections of a four-sided roadside tower. Road-space anchors are
// fixed to the course, including the fractional metre between samples.
// The far corner follows the local tangent so sides foreshorten in bends.
static void spectator(scene *s,float x,float y,float z,float heading,int side,int n)
{
    // Alternating grandstands and painted circuit boards beyond the rail.
    unsigned depth=500-(int)z*3;
    float u=road.lens/z,v=road.lens/(z+12);
    float l=160+(x+side*7.4f)*u,r=160+(x+side*7.4f+12*heading)*v;
    if ((l<0 && r<0) || (l>=320 && r>=320)) return;
    bool seats=(n%3)!=1;
    float high=seats?4.4f:2;
    for (int i=0;i<4;i++) {
        float a=y-high*(i+1)*.25f,b=y-high*i*.25f;
        unsigned c=seats?(i==3?0xeed6:i?0x2989:0x528b):(i==3?0xea64:0x1910);
        panel(s,(screen){l,road.horizon+a*u,depth},(screen){r,road.horizon+a*v,depth},
              (screen){r,road.horizon+b*v,depth},(screen){l,road.horizon+b*u,depth},c);
    }
    static const unsigned inks[]={0xdc02,0xffd0,0x241e,0xffff,0x7e99};
    for (int i=0;i<12;i++) {
        float f=i/12.f;
        float px=l+f*(r-l),scale=u+f*(v-u);
        float py=road.horizon+(y-(seats?2.45f:1.55f))*scale;
        if (seats) {
            for (int k=0;k<2;k++) {
                float sy=py+k*scale*.72f;
                rect(s,px,sy,px+scale*.52f+1,sy+.54f*scale+1,inks[(n+i*2+k)%5],depth+2,0);
            }
        } else {
            triangle(s,(screen){px,py,depth+1},(screen){px+.48f*scale,py,depth+1},
                     (screen){px-.22f*scale,py+scale,depth+1},i%3?0xffff:0xe9a4,0);
        }
    }
}

static void landmark(scene *s,float x,float y,float z,float heading,int side,int n)
{
    const race *r=s->user;
    bool rock=r->course;
    float height=rock?5+(n%4):8+(n%5)*2;
    float width=rock?6:5;
    float reach=rock?8:6;
    unsigned depth=1000-(int)z*8;
    screen a={0},b={0},c={0};
    static const float strata[]={0,.36f,.42f,.9f,1};
    int bands=rock?5:9;
    for (int i=0;i<bands;i++) {
        float h=rock?strata[i]:(float)i/8;
        float inset=rock?(i==0?-1.4f:i==1?0:i==4?1.6f:1):0;
        float left=side*(8+inset);
        float dy=y-height*h;
        float u=road.lens/z,v=road.lens/(z+reach);
        screen l={160+(x+left)*u,road.horizon+dy*u,depth+1};
        screen m={l.x+side*(width-2*inset)*u,l.y,depth+1};
        screen t={160+(x+left+heading*reach)*v,road.horizon+dy*v,depth};
        if (i) {
            unsigned front=rock?(i==2?0xef28:i==4?0xfe8a:0xc2a8):0x18ad;
            unsigned flank=rock?(i==2?0xd328:i==4?0xb209:0x8946):0x1028;
            panel(s,a,b,m,l,front);
            a.iz=l.iz=depth;
            panel(s,a,c,t,l,flank);
            if (!rock && (i==8 || (i+n)%3)) {
                unsigned light=i==8?0xffab:side>0?0xf9b2:0x467c;
                rect(s,l.x,l.y,m.x,l.y+1+u*.14f,light,depth+2,0);
                if (i==8) {
                    screen left=l,right=t;
                    l.iz=t.iz=left.iz=right.iz=depth+2;
                    left.y+=u*.35f;right.y+=v*.35f;
                    panel(s,l,t,right,left,light);
                }
            }
        }
        l.iz=depth+1;t.iz=depth;
        a=l;b=m;c=t;
    }
}

// Checkpoint gantry, including the underside of the beam and depth
// of the uprights. The transverse spacing stays fixed in world units.
static void gantry(scene *s,float x,float y,float z)
{
    float u=road.lens/z,v=road.lens/(z+1.6f);
    float top=road.horizon+(y-4.8f)*u,back=road.horizon+(y-4.8f)*v;
    unsigned trim=((race*)s->user)->course?0xff06:0x47ff;
    panel(s,(screen){160+(x-6)*u,top,1600},(screen){160+(x+6)*u,top,1600},
          (screen){160+(x+6)*v,back,1600},(screen){160+(x-6)*v,back,1600},0x18a9);
    float mid=160+x*u;
    rect(s,mid-6*u,top-u,mid+6*u,top,0x210c,1601,0);
    rect(s,mid-6*u,top-u,mid+6*u,top-u*.86f+1,trim,1602,0);
    for (int k=-1;k<=1;k+=2) {
        float a=mid+k*5.5f*u,b=160+(x+k*5.5f)*v;
        panel(s,(screen){a,top,1603},(screen){b,back,1603},
              (screen){b,road.horizon+y*v,1603},(screen){a,road.horizon+y*u,1603},0x290e);
        rect(s,a,top,a+k*.5f*u,road.horizon+y*u,trim,1604,0);
        for (int i=0;i<5;i++) {
            float l=mid+k*(.35f+i*1.1f)*u;
            rect(s,l,top-.69f*u,l+k*.55f*u,top-.24f*u,0xffff,1602,0);
        }
    }
}

#include "coupe.inc"
#include "world.inc"

void race_scene(scene *s,race *r,unsigned frame)
{
    (void)frame;
    static race shot;
    if (r->replay) {
        shot=*r;r=&shot;
        unsigned i=(head+TAPE-r->filmed+r->playhead/5)%TAPE;
        camera_sample a=tape[i],b=tape[(i+1)%TAPE];
        float f=r->playhead%5*.2f;
        r->cars[0].s=a.s+f*(b.s-a.s);
        r->cars[0].x=(a.x+f*(b.x-a.x))/16;
        r->cars[0].v=a.speed*.25f;
        r->steer=(a.steer+f*(b.steer-a.steer))/120;
        r->braking=a.brake;r->mode=RACING;r->impact=0;
        r->pitch=0;r->finish_view=0;r->showcase=0;
    }
    if (r->course) {
        scene_begin(s,r->course==2?0x6445:0xfdec);
        for (int y=0;y<106;y++) s->sky[y]=tint(0xff70,0x04be,y*32/106);
    } else backdrop(s);
    if (r->mode==COUNTDOWN || r->mode==RACING) {
        // The HUD is opaque. Cull sky details, tunnel and asphalt there.
        viewport(s,0,24,320,213);
        for (int y=0;y<24;y++) s->sky[y]=0x0845;
        for (int y=213;y<240;y++) s->sky[y]=0x0845;
    }
    s->materials=road_art[r->course];
    s->layer=race_overlay;
    s->user=r;
    car *p=r->cars;
    if (((int)loop(p->s)/160)&1) s->verge=verge[r->course];
    if (r->guide) pace_note(r);
    float base=ground(r,p->s);
    float bend=curvature(r,p->s+12);
    float sway=(p->x-r->follow)*clamp(p->v*.012f,0,.45f);
    float cam=p->x*.74f+r->steer*.28f-sway;
    if (r->impact && p->v>3) cam+=.004f*r->impact*gpu_sin(r->elapsed*2.f);
    float focal=168-clamp((p->v-22)*.23f,0,8);
    int dir=r->replay && !r->angle?-1:1;
    float car_z=6,eye=2.56f,pan=0;
    if (r->replay) {
        float phase=(r->playhead%375)/375.f;
        car_z=dir<0?14-8*phase:5+9*phase;
        cam=dir<0?-5.7f:6.1f;
        focal=288;eye=1.78f;
        // Keep contact patches on the projected road at steep viewing angles.
        // Match the projected longitudinal distance to the viewing distance.
        car_z=sqrtf(car_z*car_z+(cam-p->x)*(cam-p->x));
        pan=(cam-p->x)/car_z;
    }
    road.lens=focal;road.horizon=r->replay?106:96+2*r->pitch;
    float route=0;
    for (int i=0;i<22;i++) {
        route+=curvature(r,p->s+5*i)*62;
        road.route[i]=295+(int)clamp(route,-16,16);
    }
    road.skyline=r->course || loop(p->s)<573 || loop(p->s)>796;
    s->composite=composite;
    if (road.skyline) for (int j=24;j<105;j++) s->sky[j]=SKY_KEY;
    road.drift=(int)(p->s*(1024.f/TRACK)+bend*2600);
    memset(road.rows,0,sizeof road.rows);
    float prevx=160-cam*42,prevw=210,prevy=221;
    float gap_to_best=-1,ghost_x=0;
    if (r->trial) {
        road.delta=0;
        if (r->ghosts->best[r->course].at[MARKS-1]) {
            gap_to_best=chase(r,&ghost_x,&road.delta);
            unsigned dt=road.delta<0?-road.delta:road.delta;
            snprintf(road.split,sizeof road.split,"%c%u.%02u",road.delta<0?'-':'+',dt/100,dt%100);
        } else strcpy(road.split,"TRIAL");
    }
    float offset=3*pan,heading=0;
    float last_x=0,last_y=0,last_w=0;
    rail_joint previous={0};
    for (int k=0;k<=124;k++) {
        float z=4+k;
        float at=fmaf(dir,z-car_z,p->s);
        heading+=curvature(r,at);
        offset+=heading+pan;
        float x=160+(offset-cam)*focal/z;
        float w=5*focal/z;
        float y=road.horizon+(eye+base-ground(r,at))*focal/z;
        // Continue the nearest section to the HUD even on steep slopes.
        if (!k && y<240) {
            for (int j=(int)y<0?0:(int)y;j<240;j++) {
                float f=(j+.5f-road.horizon)/fmaxf(1,y-road.horizon);
                road.rows[j]=(road_line){160+(x-160)*f,w*f,loop(at+dir*(4/f-4))};
            }
        }
        if (k && y<prevy) {
            for (int j=(int)y;j<(int)prevy && j<240;j++) if (j>=0 && !road.rows[j].w) {
                float t=clamp((j+.5f-y)/(prevy-y),0,1);
                road.rows[j]=(road_line){x+(prevx-x)*t,w+(prevw-w)*t,loop(fmaf(-dir,t,at))};
            }
        }
        float d=loop(at);
        bool enclosed=!r->course && d>570 && d<810 && z<90;
        if (enclosed && (k%14==0 || !last_w || d>808 || z>=89)) {
            if (last_w) tunnel(s,x,y,w,last_x,last_y,last_w,k);
            last_x=x;last_y=y;last_w=w;
            if (k<36) {
                int roof=y-w*1.18f;
                rect(s,x-w*1.23f,roof,x+w*1.23f,roof+w*.08f+1,0x1974,405-k,0);
                rect(s,x-w*.39f,roof,x+w*.39f,roof+2,0x67ff,406-k,0);
                for (int side=-1;side<=1;side+=2) {
                    int edge=x+side*w*1.18f;
                    rect(s,edge-1,roof,edge+1,y,0x43f9,405-k,0);
                    rect(s,edge-2,y-w*.62f,edge+2,y-w*.27f,0xf9f6,406-k,0);
                }
            }
        }
        if (!enclosed && r->quality && z<56 && s->num<540) {
            float t=dir*(d-(int)d);
            float anchor=z-t;
            float ax=160+(offset-cam-t*(heading+pan))*focal/anchor;
            float ay=road.horizon+(eye+base-ground(r,at-dir*t))*focal/anchor;
            int turn=signs[r->course][(int)d/20];
            if (turn && (int)d%20==0 && anchor<40)
                chevron(s,offset-cam-t*(heading+pan),eye+base-ground(r,at-dir*t),anchor,focal,turn);
            if (r->course!=2 && ((int)d==240 || (int)d==980))
                overpass(s,offset-cam-t*(heading+pan),eye+base-ground(r,at-dir*t),anchor);
            if ((int)d%5==0) {
                rail_joint here={ax,ay,5*focal/anchor,600-k};
                if (previous.w) for (int side=-1;side<=1;side+=2)
                    railing(s,previous,here,side,(int)d);
                previous=here;
            }
        }
        if (z<60 && ((int)d==34 || (int)d==1040)) {
            float t=dir*(d-(int)d);
            gantry(s,offset-cam-t*(heading+pan),eye+base-ground(r,at-dir*t),z-t);
        }
        if (!enclosed && r->quality && s->num<560 && (int)d%40==12 && z<(r->quality==2?58:36)
            && (r->course || d<550 || d>815)) {
            int sector=(int)d/40;
            float t=dir*(d-(int)d);
            if (r->course==2)
                spectator(s,offset-cam-t*(heading+pan),eye+base-ground(r,at-dir*t),z-t,
                          heading+pan,sector&1?1:-1,sector);
            else landmark(s,offset-cam-t*(heading+pan),eye+base-ground(r,at-dir*t),z-t,
                     heading,sector&1?1:-1,sector);
        }
        if (!enclosed && s->num<595 && ((int)d%18)==0 && z>5 && z<(r->quality==2?68:r->quality?46:32)) {
            for (int side=-1;side<=1;side+=2) {
                int lx=x+side*w*1.22f;
                if (r->course==2) {
                    int tx=x+side*w*1.72f;
                    unsigned depth=480-k;
                    if (w>8 && tx+w>0 && tx-w<320) {
                        rect(s,tx-w*.04f,y-w*.63f,tx+w*.04f+1,y,0x4143,depth,0);
                        for (int j=0;j<3;j++) {
                            int bx=tx+(j-1)*w*.28f;
                            float h=(1.03f+.2f*((j+(int)d/18)%3))*w;
                            triangle(s,(screen){bx,y-h,depth+1},
                                     (screen){bx-.28f*w,y-w*.17f,depth+1},
                                     (screen){bx+.28f*w,y-w*.17f,depth+1},j==1?0x1a25:0x2305,0);
                            triangle(s,(screen){bx,y-h,depth+2},
                                     (screen){bx-.28f*w,y-w*.17f,depth+2},
                                     (screen){bx+.04f*w,y-w*.23f,depth+2},j==1?0x33e5:0x4467,0);
                        }
                    }
                    continue;
                }
                if (r->course) {
                    if (z<7 || k>42) continue;
                    int width=1+w*.07f;
                    if (r->quality && w>22) {
                        rect(s,lx-width,y-1,lx+w*.48f,y+w*.05f,0xbb89,1199-k,0);
                        rect(s,lx-width,y-w*.78f,lx-width+1,y,0x96ed,1201-k,0);
                    }
                    rect(s,lx-width,y-w*.78f,lx+width,y,0x140b,1200-k,0);
                    if (k<34) {
                        rect(s,lx-3*width,y-w*.5f,lx+3*width,y-w*.43f,0x1b8c,1201-k,0);
                        rect(s,lx-3*width,y-w*.66f,lx-2*width,y-w*.48f,0x1b8c,1201-k,0);
                        rect(s,lx+2*width,y-w*.59f,lx+3*width,y-w*.48f,0x1b8c,1201-k,0);
                    }
                    continue;
                }
                if (r->quality && w>20) {
                    int light=lx-side*w*.22f;
                    rect(s,light-w*.09f,y-w*.78f,light+w*.09f,y-w*.73f,0x6fff,1202-k,0);
                    rect(s,lx-side*w*.22f*(side>0),y-w*.81f,lx-side*w*.22f*(side<0)+2,y-w*.78f,0x749c,1201-k,0);
                }
                rect(s,lx,y-w*.78f,lx+1+w*.03f,y,0x5253,1200-k,0);
                rect(s,lx-w*.07f,y-w*.78f,lx+w*.07f+1,y-w*.78f+2,0xffae,1201-k,0);
            }
        }
        if (!r->replay && r->trial && gap_to_best>1 && k==(int)gap_to_best+2) {
            float t=gap_to_best-(k-2);
            float scale=road.lens/(z+t);
            float cx=160+(offset+heading*t-cam+ghost_x)*scale;
            float cy=road.horizon+(eye+base-ground(r,at+t))*scale;
            pace_car(s,cx,cy,scale,2000+(125-k)*40);
        }
        if (!r->replay && !r->trial && k<=64) for (int i=1;i<4;i++) {
            const car *other=r->cars+i;
            float depth=other->s-p->s+4.75f;
            if (depth<4 || (int)depth!=k+4) continue;
            float yaw=heading+other->lateral*.04f;
            vehicle(s,offset+heading*(depth-z)-cam+other->x,
                    eye+base-ground(r,other->s),depth,clamp(yaw,-.7f,.7f),i);
        }
        prevx=x;prevw=w;prevy=y;
    }
    float bounce=p->v>20?.012f*gpu_sin(p->s*1.6f):0;
    float yaw=r->steer*.36f+bend*6;
    float dz=4.75f,dx=p->x-cam;
    if (r->showcase) {
        float a=(240-r->showcase)*.01309f;
        yaw=.99f*gpu_sin(2*a);
        dx=-1.42f*gpu_sin(yaw);
        dz=4.75f+.65f*gpu_sin(a);
    } else if (r->mode==COUNTDOWN && r->countdown>175) {
        float k=(r->countdown-175)*.008f;
        dz+=1.3f*k;dx-=.9f*k;yaw+=.61f*k;
    } else if (r->finish_view) {
        float k=(170-r->finish_view)/170.f;
        dz+=k*8;dx+=k*3;yaw=-.48f*k;
    }
    if (r->replay) {
        dz=car_z-1.25f;
        dx=0;
        yaw=(dir<0?3.14159f:0)+asinf(pan)+r->steer*.16f;
    } else trail(s,cam,focal);
    hero_setup(r,dx,eye-bounce,dz+1.25f,yaw);
    snprintf(road.speed,sizeof road.speed,"%3u",(unsigned)(p->v*3.6f));
    snprintf(road.position,sizeof road.position,"%u/4",r->position);
    snprintf(road.lap,sizeof road.lap,"%u/3",r->lap);
    clock_text(road.time,r->trial && r->mode!=FINISHED?r->elapsed-r->lap_start:r->elapsed);
    clock_text(road.best,r->trial?r->ghosts->best[r->course].at[MARKS-1]:r->record);
    road.count[0]='0'+(r->countdown+99)/100;road.count[1]=0;
}
