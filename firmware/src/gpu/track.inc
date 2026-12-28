// Chase-camera projection. The road is a strip of cross sections with
// a screen-space span for each visible row. Cars use the same camera.
#include <stdio.h>
#include <stdlib.h>
typedef struct { int16_t x,w; uint16_t at; } road_line;
static struct {
    road_line rows[240];
    int skyline,drift,delta;
    char split[16];
    int direction;
    bool brake;
    char approach[12];
    char speed[8],lap[12],position[8],time[16],best[18],count[4];
} road;

static void clock_text(char *dst,unsigned ticks)
{
    snprintf(dst,16,"%u:%02u.%02u",ticks/6000,ticks/100%60,ticks%100);
}

// Two parallax layers of sandstone buttes. Their width and terraced
// faces are functions of height, so no panorama needs to live in flash.
static void desert(scene *s,packet *p,int y)
{
    if (y<24 || y>=106) return;
    int dy=y-53;
    if (dy>=-22 && dy<=22) {
        int dx=sqrtf(484-dy*dy);
        bar(s,p,72-dx,73+dx,1,0xfffc);
    }
    if ((y>=39 && y<=41) || (y>=43 && y<=45)) {
        int x=210+(road.drift/3)%80;
        bar(s,p,x-(y<42?13:43),x+38,2,0xd7bf);
    }
    for (int level=0;level<2;level++) {
        int shift=(road.drift+2048)/(2-level);
        for (int i=0;i<6;i++) {
            unsigned h=(unsigned)(i+(shift>>6)+level*31)*2654435761u;
            int x=i*64+32-(shift&63);
            int top=level?58+(h>>27):48+(h>>28);
            int d=y-top;
            if (d<0) continue;
            int w=7+(int)(h&7)+d/6+(d>16?d-16:0);
            unsigned color=level?(d<3?0xff07:(d/6&1)?0xd30a:0xc2aa):0xcd13;
            bar(s,p,x-w,x+w,2+level,color);
            if (level && d>2) bar(s,p,x+w/3,x+w,4,0x912a);
        }
    }
}

static void horizon(scene *s,packet *p,int y)
{
    if (((race*)s->user)->course) { desert(s,p,y);return; }
    if (!road.skyline) return;
    const race *r=s->user;
    if (y<67 && r->quality==2) {
        for (int i=0;i<3;i++) {
            unsigned seed=(unsigned)(y*13+i*733)*2654435761u;
            seed^=seed>>13;seed*=2246822519u;
            if ((seed>>18)%3) continue;
            int x=(int)((seed>>12)+road.drift)%320;
            bar(s,p,x,x+1+(int)(seed%5==1),1,0xacef);
        }
    }
    int dy=y-54;
    if (dy>=-25 && dy<=25 && (dy<0 || (dy%5)<3)) {
        int dx=sqrtf(625-dy*dy);
        bar(s,p,212-dx,213+dx,1,tint(0xff47,0xf86e,(25-dy)*32/50));
    }
    if (y<49 || y>124 || (y>=91 && road.rows[y].w>=166)) return;
    // Below the windows the towers form a single sea wall. This
    // frees command slots for the portal and traffic at the horizon.
    if (y>=88) {
        bar(s,p,0,320,2,y<92?0x282e:0x182b);
        return;
    }
    // Distant towers move at half the speed of the waterfront.
    if (r->quality==2 && y<78 && (r->mode==RACING || r->mode==COUNTDOWN)) {
        int drift=(road.drift+2048)/2;
        for (int i=0;i<12;i++) {
            int x=i*29-drift%29;
            unsigned h=(unsigned)(i+drift/29)*2654435761u;
            int roof=45+(h>>27);
            if (y>=roof) bar(s,p,x,x+23,1,y==roof?0xb1b5:0x50f1);
            if (y<roof && y>=roof-6 && (h&1))
                bar(s,p,x+7,x+9,1,y==roof-6?0xffba:0x70b0);
        }
    }
    for (int i=0;i<16;i++) {
        unsigned h=(unsigned)(i+((road.drift+2048)>>5))*2654435761u;
        int x=i*32-((road.drift+2048)&31);
        if (x>=320) break;
        int top=53+(h>>27);
        if (y>=top) {
            bar(s,p,x,x+31,2,(h&4)?0x182b:0x10ac);
            if (r->quality==2 && y<81) {
                bar(s,p,x,x+4,3,(h&1)?0x30ef:0x28cf);
                if (y>top+1 && (y%4==0) && (h&1))
                    bar(s,p,x+20,x+27,3,(h&4)?0xfad1:0x44bc);
            }
            if (y==top && (h&8)) bar(s,p,x,x+28,3,0xe98e);
            if (r->quality && y>top+3 && y<90 && y%6<2 && h&2)
                bar(s,p,x+3,x+11+(h&8),3,(h&4)?0x454f:0x98b1);
        }
    }
}

static void asphalt(scene *s,packet *p,int y)
{
    road_line line=road.rows[y];
    int x=line.x,w=line.w,d=line.at;
    if (!w) return;
    int a=x-w,b=x+w;
    int kerb=1+w/15;
    int stripe=1+w/45;
    bool mesa=((race*)s->user)->course;
    bool tunnel=!mesa && d>570 && d<810;
    if (mesa) {
        unsigned sand=(d/8&1)?0xfd6a:0xfe0c;
        bar(s,p,0,a,5,sand);
        bar(s,p,b,320,5,sand);
    } else if (tunnel) {
        bar(s,p,0,a,5,(d/5&1)?0x2191:0x190b);
        bar(s,p,b,320,5,(d/5&1)?0x2191:0x190b);
    }
    bar(s,p,a-3*kerb,a,6,mesa?0xe42a:0x1a75);
    bar(s,p,b,b+3*kerb,6,mesa?0xe42a:0x1a75);
    unsigned border=(d/4&1)?(mesa?0xd142:0xf94e):0xf75d;
    bar(s,p,a-kerb,a,7,border);
    bar(s,p,b,b+kerb,7,border);
    bar(s,p,a,b,8,mesa?((d/4&1)?0x52ad:0x5ace):tunnel?0x10e9:(d/4&1)?0x294e:0x292d);
    // Reflected kerb lights wash the edges of the asphalt. In the
    // desert the same perspective bands read as darker wheel tracks.
    if (((race*)s->user)->quality && w>18) {
        unsigned edge=mesa?0x4a6c:tunnel?0x2170:0x29b3;
        for (int side=-1;side<=1;side+=2) {
            int track=x+side*w*(mesa?6:8)/10;
            bar(s,p,track-kerb*2,track+kerb*2,8,edge);
            if (!mesa) {
                int rail=x+side*(w-kerb);
                bar(s,p,rail-kerb,rail+kerb,8,(d/4&1)?0x5994:0x2a97);
            }
        }
    }
    bar(s,p,a,a+stripe,9,mesa?0xffce:0x37fb);
    bar(s,p,b-stripe,b,9,mesa?0xffce:0x37fb);
    if (mesa) {
        if ((d%10)<6) bar(s,p,x-stripe,x+stripe,10,0xffb3);
    } else if ((d%12)<6) {
        bar(s,p,x-w/3,x-w/3+stripe,10,0x9538);
        bar(s,p,x+w/3,x+w/3+stripe,10,0x9538);
    }
    if (d>=TRACK-3) {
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

static void race_overlay(scene *s,packet *p,int y,int front)
{
    race *r=s->user;
    if (!front) {
        if (y<s->top || y>=s->bottom) return;
        horizon(s,p,y);
        asphalt(s,p,y);
        return;
    }
    unsigned cyan=r->course?0xff06:0x57ff,hot=r->course?0x6fff:0xfb48,white=0xffff;
    if (r->battery_warning) show_low_battery(s,p,y);
    if (r->mode==READY || r->mode==PAUSED || r->mode==FINISHED) {
        const char *label=r->mode==READY?(r->course?"RED MESA":"NIGHT RUN"):r->mode==PAUSED?"PAUSED":"FINISH";
        int start=163-(int)strlen(label)*15;
        if (y>=34 && y<90) bar(s,p,10,310,65535,0x0846);
        if (y==34 || y==89) bar(s,p,10,310,65535,hot);
        caption(s,p,start+2,49,6,y,label,0xa011);
        caption(s,p,start,46,6,y,label,white);
        if (y>=204 && y<232) bar(s,p,10,310,65535,0x0846);
        if (r->mode==READY && r->ghosts) {
            if (y>=91 && y<111) bar(s,p,10,310,65535,0x0846);
            caption(s,p,42,96,2,y,"TRIGGER",cyan);
            caption(s,p,135,96,2,y,r->trial?"TIME TRIAL":"ARCADE RACE",hot);
        }
        if (r->ghosts && (r->mode==READY || r->mode==PAUSED)) {
            int top=r->mode==READY?112:91;
            if (y>=top && y<top+20) bar(s,p,10,310,65535,0x0846);
            caption(s,p,42,top+5,2,y,"SELECT",cyan);
            caption(s,p,135,top+5,2,y,r->detail==2?"HALF ROWS":r->detail?"4/5 ROWS":"NATIVE",white);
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
        } else if (r->mode==READY) {
            caption(s,p,40,207,2,y,"LEFT / RIGHT   COURSE ",white);
            caption(s,p,258,207,2,y,r->course?"2/2":"1/2",hot);
            caption(s,p,81,220,2,y,"OK START  3 LAPS",cyan);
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
    caption(s,p,12,219,3,y,road.speed,white);
    caption(s,p,62,224,2,y,"KM/H",cyan);
    if (r->guide) navigator(s,p,y);
    else if (y>=223 && y<231) {
        bar(s,p,117,306,65535,0x294d);
        bar(s,p,117,117+(int)(r->cars[0].v*3.2f),65535,r->skid?0xf9a8:hot);
    }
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
        float u=168/z,v=168/(z+reach);
        screen l={160+(x+left)*u,96+dy*u,depth+1};
        screen m={l.x+side*(width-2*inset)*u,l.y,depth+1};
        screen t={160+(x+left+heading*reach)*v,96+dy*v,depth};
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
    float u=168/z,v=168/(z+1.6f);
    float top=96+(y-4.8f)*u,back=96+(y-4.8f)*v;
    unsigned trim=((race*)s->user)->course?0xff06:0x47ff;
    panel(s,(screen){160+(x-6)*u,top,1600},(screen){160+(x+6)*u,top,1600},
          (screen){160+(x+6)*v,back,1600},(screen){160+(x-6)*v,back,1600},0x18a9);
    float mid=160+x*u;
    rect(s,mid-6*u,top-u,mid+6*u,top,0x210c,1601,0);
    rect(s,mid-6*u,top-u,mid+6*u,top-u*.86f+1,trim,1602,0);
    for (int k=-1;k<=1;k+=2) {
        float a=mid+k*5.5f*u,b=160+(x+k*5.5f)*v;
        panel(s,(screen){a,top,1603},(screen){b,back,1603},
              (screen){b,96+y*v,1603},(screen){a,96+y*u,1603},0x290e);
        rect(s,a,top,a+k*.5f*u,96+y*u,trim,1604,0);
        for (int i=0;i<5;i++) {
            float l=mid+k*(.35f+i*1.1f)*u;
            rect(s,l,top-.69f*u,l+k*.55f*u,top-.24f*u,0xffff,1602,0);
        }
    }
}

#include "coupe.inc"

void race_scene(scene *s,race *r,unsigned frame)
{
    (void)frame;
    if (r->course) {
        scene_begin(s,0xfdec);
        for (int y=0;y<106;y++) s->sky[y]=tint(0xff70,0x04be,y*32/106);
    } else backdrop(s);
    if (r->mode==COUNTDOWN || r->mode==RACING) {
        // The HUD is opaque. Cull sky details, tunnel and asphalt there.
        viewport(s,0,24,320,213);
        for (int y=0;y<24;y++) s->sky[y]=0x0845;
        for (int y=213;y<240;y++) s->sky[y]=0x0845;
    }
    s->layer=race_overlay;
    s->user=r;
    car *p=r->cars;
    if (r->guide) pace_note(r);
    float base=ground(r,p->s);
    float bend=curvature(r,p->s+12);
    float cam=p->x*.74f+r->steer*.28f;
    road.skyline=loop(p->s)<573 || loop(p->s)>796;
    road.drift=(int)(p->s*.14f+bend*2600);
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
    float offset=0,heading=0;
    float last_x=0,last_y=0,last_w=0;
    for (int k=0;k<=124;k++) {
        float z=4+k;
        float at=p->s+z-6;
        heading+=curvature(r,at);
        offset+=heading;
        float x=160+(offset-cam)*168/z;
        float w=5*168/z;
        float y=96+(3.0f+base-ground(r,at))*168/z;
        if (k && y<prevy) {
            for (int j=(int)y;j<(int)prevy && j<240;j++) if (j>=0 && !road.rows[j].w) {
                float t=clamp((j+.5f-y)/(prevy-y),0,1);
                road.rows[j]=(road_line){x+(prevx-x)*t,w+(prevw-w)*t,loop(at-t)};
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
        if (z<60 && ((int)d==34 || (int)d==1040)) {
            float t=d-(int)d;
            gantry(s,offset-cam-t*heading,3+base-ground(r,at-t),z-t);
        }
        if (!enclosed && r->quality && (int)d%40==12 && z<(r->quality==2?58:36)
            && (r->course || d<550 || d>815)) {
            int sector=(int)d/40;
            float t=d-(int)d;
            landmark(s,offset-cam-t*heading,3+base-ground(r,at-t),z-t,
                     heading,sector&1?1:-1,sector);
        }
        if (!enclosed && ((int)d%18)==0 && z>5 && z<(r->quality==2?68:r->quality?46:32)) {
            for (int side=-1;side<=1;side+=2) {
                int lx=x+side*w*1.22f;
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
        if (r->trial && gap_to_best>1 && k==(int)gap_to_best+2) {
            float t=gap_to_best-(k-2);
            float scale=168/(z+t);
            float cx=160+(offset+heading*t-cam+ghost_x)*scale;
            float cy=96+(3.0f+base-ground(r,at+t))*scale;
            pace_car(s,cx,cy,scale,2000+(125-k)*40);
        }
        if (!r->trial && k<=64) for (int i=1;i<4;i++) {
            const car *other=r->cars+i;
            float depth=other->s-p->s+4.75f;
            if (depth<4 || (int)depth!=k+4) continue;
            float yaw=heading+other->lateral*.04f;
            vehicle(s,offset+heading*(depth-z)-cam+other->x,
                    3+base-ground(r,other->s),depth,clamp(yaw,-.7f,.7f),i);
        }
        prevx=x;prevw=w;prevy=y;
    }
    float bounce=p->v>20 && (r->elapsed/11&1)?.022f:0;
    vehicle(s,p->x-cam,3-bounce,4.75f,r->steer*.36f+bend*6,0);
    snprintf(road.speed,sizeof road.speed,"%3u",(unsigned)(p->v*3.6f));
    snprintf(road.position,sizeof road.position,"%u/4",r->position);
    snprintf(road.lap,sizeof road.lap,"%u/3",r->lap);
    clock_text(road.time,r->trial && r->mode!=FINISHED?r->elapsed-r->lap_start:r->elapsed);
    clock_text(road.best,r->trial?r->ghosts->best[r->course].at[MARKS-1]:r->record);
    road.count[0]='0'+(r->countdown+99)/100;road.count[1]=0;
}
