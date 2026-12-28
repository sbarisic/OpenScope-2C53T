// Two independent stretches can occupy a scanline across a switchback.
// Store reciprocal depth and station instead of a terrain framebuffer.
typedef struct { int16_t l,h; uint16_t z,d; } strip;
static struct {
    strip line[240][2];
    float x,y,z,sn,cs,lens,horizon,pitch,roll;
    int drift,skyline,view,dirt;
    unsigned stain;
    char time[20],speed[12],info[32],call[20],next[12],split[26],total[28];
} road;
#include "hero.inc"
enum { SKY_KEY=0xf81e };
static vec3 relative(float x,float y,float z)
{
    x-=road.x;z-=road.z;
    return (vec3){x*road.cs-z*road.sn,road.y-y,x*road.sn+z*road.cs};
}
static vec3 roadside(patch a,float x)
{
    return relative(a.x+x*gpu_cos(a.yaw),a.y-a.bank*x,a.z-x*gpu_sin(a.yaw));
}
static void put_strip(strip *row,strip b)
{
    for(int i=0;i<2;i++) {
        strip a=row[i];
        if(!a.z){row[i]=b;return;}
        if(abs((int)a.d-b.d)<46 && a.l<=b.h+1 && b.l<=a.h+1) {
            row[i]=(strip){a.l<b.l?a.l:b.l,a.h>b.h?a.h:b.h,a.z>b.z?a.z:b.z,
                          (a.d+b.d)/2};
            return;
        }
        if(a.z<b.z){row[i]=b;b=a;}
    }
}
static void ribbon(vec3 a,vec3 b,vec3 c,vec3 d,int metres)
{
    vec3 in[]={a,b,c,d};
    struct vertex { float x,y,q,d; } out[6];
    int n=0;
    float low=213,high=24;
    for(int i=0;i<4;i++) {
        vec3 p=in[i],q=in[(i+1)%4];
        float f=i<2?0:4,g=i==0 || i==3?0:4;
        for(int j=0;j<2;j++) {
            vec3 t=p;float dist=f;
            if(!j){if(p.z<1.2f)continue;}
            else {
                if((p.z<1.2f)==(q.z<1.2f)) continue;
                float k=(1.2f-p.z)/(q.z-p.z);
                t=(vec3){mixf(p.x,q.x,k),mixf(p.y,q.y,k),1.2f};dist=mixf(f,g,k);
            }
            float iz=1/t.z,y=road.horizon+t.y*road.lens*iz;
            out[n++]=(struct vertex){160+t.x*road.lens*iz,y,iz,dist*iz};
            low=fminf(low,y);high=fmaxf(high,y);
        }
    }
    for(int y=(int)fmaxf(24,low);y<213 && y+.5f<high;y++) {
        float l=32700,h=-32700,iz=0,s=0;
        for(int j=0;j<n;j++){
            struct vertex u=out[j],v=out[j+1==n?0:j+1];
            if((u.y<=y+.5f)==(v.y<=y+.5f)) continue;
            float t=(y+.5f-u.y)/(v.y-u.y);
            float x=mixf(u.x,v.x,t);
            l=fminf(l,x);h=fmaxf(h,x);
            iz+=mixf(u.q,v.q,t);s+=mixf(u.d,v.d,t);
        }
        if(l<320 && h>0 && h-l>=.5f && iz>0)
            put_strip(road.line[y],(strip){clamp(l+.5f,-16000,16000),clamp(h+.5f,-16000,16000),
                clamp(10000*iz,1,64000),clamp((metres+s/iz)*10,0,32000)});
    }
}
static void bank_faces(scene *s,patch a,patch b,int d,int side,int c)
{
    bool bridge=c==0 && d>=576 && d<632;
    if(!bridge && c!=2 && !(c==1 && side<0))return;
    float w=side*boundary(c,d,side);
    vec3 u=roadside(a,w),v=roadside(b,w);
    if(u.z<1.6f || v.z<1.6f || (u.z>85 && v.z>85))return;
    float f=road.lens/u.z,g=road.lens/v.z;
    float ht=bridge?.82f:c==1?4.f:.65f;
    screen l={160+u.x*f,road.horizon+u.y*f,20000/u.z};
    screen r={160+v.x*g,road.horizon+v.y*g,20000/v.z};
    screen lt=l,rt=r;
    lt.y-=ht*f;rt.y-=ht*g;
    if((l.x<0 && r.x<0) || (l.x>320 && r.x>320))return;
    int col=bridge?0x61e3:c==1?0x83a9:0xb5bc;
    triangle(s,l,r,lt,col,0);triangle(s,r,lt,rt,col+0x841,0);
    if(u.z<35){
        l=lt;r=rt;
        l.y-=.11f*f;r.y-=.11f*g;
        col=bridge?0xfda6:c==1?0xc4ec:0xffdf;
        triangle(s,l,r,lt,col,GPU_DECAL);triangle(s,r,lt,rt,col,GPU_DECAL);
    }
}
static void dressing(scene *s,race *r,patch a,int d,int side)
{
    int c=r->course;
    bool bridge=!c && d>=576 && d<632;
    bool bank=(c==1 && side<0) || bridge || c==2;
    bool tree=d%12==0;
    if(!bank && !tree && d%20) return;
    float w=bank?boundary(c,d,side):a.width+(tree?2.25f:.25f);
    vec3 t=roadside(a,w*side);
    if(t.z<1.7f || t.z>104) return;
    float f=road.lens/t.z,q=20000/t.z;
    int x=160+t.x*f,y=road.horizon+t.y*f,h=f*1.6f+1;
    if(x<-h*2 || x>320+h*2 || y<24 || y>213+6*h) return;
    if(bank && (c!=2 || !tree)) return;
    if(!tree || d==0) {
        if(d>0 && (unsigned)d==r->broken_sign) return;
        rect(s,x-1,y-h,x+2,y,0xfffb,q,0);
        rect(s,x-1,y-h,x+2,y-h/2,side>0?0xf942:0x1062,q+1,0);
    } else if(c==1 || (!c && d>880 && d<952)) {
        triangle(s,(screen){x-h,y,q},(screen){x,y-h,q},(screen){x+h,y,q},c?0xc44a:0x8ac5,0);
    } else if(c==2 && d>2190) {
        rect(s,x-h,y-h*2,x+h,y,0x5228,q,0);
        triangle(s,(screen){x-h-2,y-h*2,q},(screen){x,y-h*3,q},(screen){x+h+2,y-h*2,q},0xe71f,0);
        rect(s,x-h/2,y-h,x+h/2,y-h/2,0xff88,q+1,0);
    } else {
        int top=y-h*(3+(d/12%3)),b=h/10+1;
        rect(s,x-b,y-h,x+b,y,0x5143,q,0);
        triangle(s,(screen){x-h,y-h/3,q+1},(screen){x,top,q+1},(screen){x+h,y-h/3,q+1},
                 c?0x1950:d%24?0x11a6:0x21e5,0);
        if(t.z<50) triangle(s,(screen){x-h*.65f,y-h,q+2},(screen){x,top,q+2},
            (screen){x+h*.4f,y-h,q+2},c?0xa57b:0x3b47,GPU_DECAL);
    }
}
static void road_layer(scene *s,packet *p,int y,int front)
{
    if(front || y<24 || y>=213)return;
    race *r=s->user;
    for(int j=1;j>=0;j--){
        strip a=road.line[y][j];
        int l=a.l,h=a.h,w=h-l,d=a.d/10;
        if(!a.z || w<1)continue;
        int m=stages[r->course].points[d/4].surface;
        int edge=w/24+1;
        unsigned shoulder=r->course==2?0xe73f:r->course?0xb4ca:0x8b66;
        if(!s->cheap && !j && w>53 && m!=WOOD && r->quality) {
            int du=8192/w;
            if(l>0)material_bar(s,p,0,l,2,2,-l*du,du,a.d*103,4*256,0);
            if(h<320)material_bar(s,p,h,320,2,3,0,du,a.d*103,5*256,0);
        }
        bar(s,p,l-edge,h+edge,a.z-1,shoulder);
        if(s->cheap || w<12 || m==WOOD || m==ICE || (m==GRAVEL && r->course)){
            bar(s,p,l,h,a.z,m==WOOD?(a.d%6<2?0x7ae6:0xb44a):m==ICE?0x957b:
                m==SNOW?0xc61d:m==TARMAC?0x526a:0xa48b);
        } else {
            int du=(8192+w/2)/w;
            int shade=m==MUD?0:m==SNOW?2:(d/12)%4==2?1:2;
            material_bar(s,p,l,h,a.z,64|((y&1)<<7)|(w>95?0:w>48?5:25),
                         du/2,du,a.d*1024/10,shade*256,0);
        }
        if(!s->cheap && w>32 && m!=WOOD) {
            if(m==TARMAC) {
                bar(s,p,l,l+edge/2,a.z+1,0xce39);bar(s,p,h-edge/2,h,a.z+1,0xce39);
            } else if(d%13!=0){
                for(int k=3;k<=5;k+=2){
                    int x=l+w*k/8;
                    bar(s,p,x-edge/2,x+edge/2,a.z+1,m==SNOW?0x94f8:0x8244);
                }
            }
        }
        if(!s->cheap && !j && r->quality && w>55 && r->marks && !r->replay) {
            for(int i=0;i<16;i++){
                if(!r->rubber[i].age || fabsf(a.d*.1f-r->rubber[i].s)>.43f) continue;
                int x=(l+h)/2+r->rubber[i].x*w/(2*r->width);
                bar(s,p,x-w/9-1,x-w/9+2,a.z+2,0x39c8);
                bar(s,p,x+w/9-1,x+w/9+2,a.z+2,0x39c8);
                break;
            }
        }
        if(d==length(r) || (d%100==0 && w>50))
            bar(s,p,l,l+edge,a.z+2,0xffe0);
    }
}

// Finish the HUD on the expanded RGB565 scanline. This keeps the GPU
// packet budget independent of the number of characters in the pace notes.
enum { INK=0x0844,AMBER=0xfd46,MINT=0x4ff8,WHITE=0xffff,SOFT=0xadbb };
static void fill(uint16_t *p,int l,int h,unsigned color)
{
    if(l<0)l=0;
    for(int x=l;x<h && x<320;x++)p[x]=color;
}
static void label(uint16_t *p,int x,int y,int size,const char *str,unsigned color)
{
    if(y<0 || y>=5*size)return;
    while(*str && x<320) {
        unsigned mask=glyph(*str++)>>(16-4*(y/size));
        for(int j=0;j<4;j++,x+=size)if(mask&(8>>j))fill(p,x,x+size,color);
        x+=size;
    }
}
static const char *names[]={"PINE RIDGE","COPPER PASS","FROST VALLEY"};
static const char *types[]={"KITE AWD","FINCH FWD","LYNX RWD"};
static const char *toggle(int x){return x?"ON":"OFF";}
static void clock_text(char *dst,unsigned ms)
{
    snprintf(dst,18,"%02u:%02u.%03u",ms/60000,ms/1000%60,ms%1000);
}
static void describe(char *dst,const rally_note *a,int len)
{
    static const char *words[]={"HP","1","2","3","4","5","6","JUMP","BRIDGE","NO CUT","DUST","ICE","FINISH"};
    if(a->at>=len) strcpy(dst,"FINISH");
    else if(a->dir)snprintf(dst,12,"%c%s",a->dir>0?'R':'L',words[a->severity]);
    else strcpy(dst,words[a->severity]);
}
static void prepare_hud(race *r)
{
    int len=length(r);
    clock_text(road.time,r->finish_ms?r->finish_ms:rally_time(r));
    snprintf(road.speed,sizeof road.speed,"%03u",(unsigned)(r->cars[0].v*3.6f+.5f));
    snprintf(road.info,sizeof road.info,"%dM  DMG %u",len-(int)r->cars[0].s,r->car.damage);
    const rally_note *a=stages[r->course].notes+r->note;
    describe(road.call,a,len);
    if(a->at<len)describe(road.next,a+1,len);else *road.next=0;
    unsigned dist=(unsigned)fmaxf(0,(a->at<len?a->at:len)-r->cars->s);
    snprintf(road.call+strlen(road.call),12," %uM",dist);
    snprintf(road.split,sizeof road.split,"S%u  %+d MS",r->sequence,r->delta);
    clock_text(road.total,r->event_ms);
    if(r->mode==FINISHED || r->mode==PAUSED)
        snprintf(road.info,sizeof road.info,"PEN +%uS   DAMAGE %u",r->penalty/1000,r->car.damage);
    if(r->mode==FINISHED)snprintf(road.split,sizeof road.split,"REPAIRS %u",r->repairs);
    if(r->mode==READY) {
        unsigned best=r->ghosts?r->ghosts->times[r->course][r->model]:0;
        if(best)clock_text(road.total,best);else strcpy(road.total,"--:--.---");
    }
}
static void hud(const race *r,uint16_t *p,int y)
{
    if(r->mode==READY) {
        if(y<45 || y>=200)fill(p,0,320,INK);
        if(y==44 || y==200)fill(p,0,320,AMBER);
        label(p,9,y-6,3,r->kind==PROVING?"TEST 600M":names[r->course],WHITE);
        label(p,204,y-9,2,r->kind==PROVING?"PRACTICE":r->kind?"RALLY 3 SS":"TIME TRIAL",AMBER);
        label(p,9,y-28,2,r->kind==PROVING?"GRAVEL":r->course==1?"TARMAC 3KM":r->course?"SNOW 2.6KM":"GRAVEL 2.4KM",SOFT);
        label(p,170,y-28,2,"BEST",SOFT);label(p,220,y-28,2,r->kind?"--:--.---":road.total,MINT);
        label(p,9,y-207,2,"UP/DN",SOFT);label(p,70,y-207,2,types[r->model],WHITE);
        label(p,9,y-224,2,"L/R STAGE  TRIG MODE",SOFT);
        label(p,173,y-207,2,r->manual?"MAN":"AUTO",AMBER);
        if(y>=206 && y<235)fill(p,228,314,AMBER);
        label(p,247,y-216,2,"OK GO",INK);
        return;
    }
    if(y<24 || y>=213) fill(p,0,320,INK);
    if(r->mode==PAUSED || r->mode==FINISHED){
        bool pause=r->mode==PAUSED;
        if(y<126)fill(p,0,320,INK);
        if(y==125)fill(p,0,320,AMBER);
        label(p,12,y-8,3,pause?"PAUSE":"FINISH",AMBER);
        label(p,166,y-8,3,road.time,WHITE);
        label(p,12,y-33,2,road.info,SOFT);
        if(pause){
            label(p,12,y-53,2,"UP ABS",WHITE);label(p,110,y-53,2,toggle(r->abs_on),MINT);
            label(p,165,y-53,2,"DOWN TC",WHITE);label(p,266,y-53,2,toggle(r->tc),MINT);
            label(p,12,y-70,2,"MOVE BOX",WHITE);label(p,110,y-70,2,r->manual?"MAN":"AUTO",MINT);
            label(p,165,y-70,2,"PRM SFX",WHITE);label(p,266,y-70,2,toggle(!r->sound_off),MINT);
            label(p,12,y-87,2,"SEL GHOST",WHITE);label(p,110,y-87,2,toggle(r->ghost_visible),MINT);
            label(p,165,y-87,2,"RACK",WHITE);label(p,233,y-87,2,r->direct?"DIRECT":"SCALED",MINT);
            label(p,12,y-106,2,"RIGHT RACK   TRIG QUIT",SOFT);
        } else {
            label(p,12,y-54,2,names[r->course],SOFT);
            label(p,12,y-75,2,"TOTAL",SOFT);label(p,105,y-75,2,road.total,MINT);
            if(r->kind==CHAMPIONSHIP && r->course<2) {
                label(p,12,y-99,2,"UP SERVICE",WHITE);label(p,165,y-99,2,road.split,SOFT);
            }
        }
        label(p,12,y-222,2,"CH1 REPLAY",SOFT);label(p,189,y-222,2,pause?"OK RESUME":"OK NEXT",MINT);
        return;
    }
    label(p,8,y-7,2,r->replay?"REPLAY":road.time,WHITE);
    label(p,125,y-7,2,r->replay?"CH2 CAMERA":road.info,SOFT);
    int end=r->cars[0].s*320/length(r);
    if(y>=21 && y<24)fill(p,0,end,AMBER);
    if(r->rate && !r->battery_warning) {
        char fps[12];snprintf(fps,sizeof fps,"%u",r->rate/10);
        label(p,281,y-7,2,fps,MINT);
    }
    if(r->mode==COUNTDOWN){
        if(y>=53 && y<101)fill(p,128,192,INK);
        char n[]={(char)('1'+(r->countdown-1)/100),0};
        label(p,146,y-59,7,n,AMBER);
    } else if(!r->replay && (r->missed || r->lock || (r->launch && r->elapsed<200))) {
        if(y>=31 && y<54)fill(p,6,198,INK);
        label(p,14,y-38,2,r->missed?"MISSED GATE  AUTO":r->lock?"RECOVERY / HIT":"FALSE START +3S",0xfaeb);
    } else if(!r->replay && r->guide) {
        const rally_note *a=stages[r->course].notes+r->note;
        int dir=a->at<length(r)?a->dir:0;
        int left=dir?38:13;
        if(y>=29 && y<55)fill(p,6,left+6+15*strlen(road.call),INK);
        int k=y-33;
        if(dir && k>=0 && k<19) {
            int x=21+dir*6;
            if(k<11) {
                int tip=x-dir*abs(k-5);
                fill(p,tip-2,tip+2,WHITE);
            }
            if(k>=4 && k<8)fill(p,14,28,WHITE);
            if(k>=5)fill(p,19-dir*5,23-dir*5,WHITE);
            if(!a->severity && k>=5 && k<15)fill(p,x-2,x+2,WHITE);
        }
        label(p,left,y-35,3,road.call,r->cue?WHITE:AMBER);
        if(*road.next && y>=57 && y<74)fill(p,6,22+10*strlen(road.next),INK);
        label(p,13,y-60,2,road.next,WHITE);
    }
    if(r->split_age && !r->replay) {
        if(y>30 && y<53)fill(p,181,320,INK);
        label(p,187,y-37,2,road.split,r->delta>0?0xfd49:MINT);
    }
    label(p,8,y-219,3,road.speed,WHITE);label(p,60,y-222,2,"KM/H",SOFT);
    if(y>=214)fill(p,113,144,AMBER);
    char gear[]={r->car.gear<0?'R':(char)('0'+r->car.gear),0};
    label(p,122,y-219,3,gear,INK);
    if(y>=220 && y<232)for(int j=0;j<16;j++)
        fill(p,155+10*j,163+10*j,r->car.rpm>500*j?(j>12?0xfb07:MINT):0x322a);
}
static void finish_row(const scene *s,uint16_t *p,unsigned y)
{
    const race *r=s->user;
    if(y>=24 && y<(unsigned)road.skyline) {
        const uint16_t *sky=r->course==2?winter_sky:panorama[r->course?1:2];
        int dy=(int)y-road.skyline+56;
        unsigned bg=tint(r->course==2?0xf471:0xf77f,r->course==2?0x186c:0x249c,y*32/road.skyline);
        for(int x=0;x<320;x++)if(p[x]==SKY_KEY) {
            unsigned u=(x+road.drift)&511;
            unsigned n=dy<0?0:(sky[16+dy*128+(u>>2)]>>(4*(u&3)))&15;
            p[x]=n?sky[n]:bg;
        }
    }
    if(!road.view) hero_row(p,y);
    else if(road.view==1 && y>=189) {
        int pad=1200/(y-184);
        fill(p,pad,320-pad,0xb083);fill(p,pad+8,312-pad,0xe926);
        fill(p,144,176,WHITE);
    }
    hud(r,p,y);
    if(r->battery_warning && y<22) {
        fill(p,222,320,0xb804);label(p,231,y-7,2,"LOW BAT",WHITE);
    }
}

static void ghost(scene *s,race *r)
{
    ghost_bank *bank=r->ghosts;
    if(!bank || !r->ghost_visible || r->mode!=RACING || r->replay || r->kind==PROVING ||
        bank->model[r->course]!=r->model)return;
    const ghost_lap *lap=bank->best+r->course;
    unsigned ms=rally_time(r),lo=0,hi=length(r)/8;
    if(!lap->at[MARKS-1] || ms>=lap->at[hi])return;
    while(hi>lo+1) {
        unsigned mid=(lo+hi)/2;
        if(lap->at[mid]>ms)hi=mid;else lo=mid;
    }
    float f=(float)(ms-lap->at[lo])/(lap->at[hi]-lap->at[lo]);
    vec3 v=roadside(road_at(r,(lo+f)*8),mixf(lap->x[lo],lap->x[hi],f)/16);
    if(v.z<3 || v.z>95)return;
    float w=road.lens/v.z;
    int x=160+v.x*w,y=road.horizon+v.y*w;
    rect(s,x-w,y-w,x+w,y,0x4ffd,20000/v.z,GPU_BLEND);
    rect(s,x-w*.7f,y-w*1.35f,x+w*.7f,y-w,0xadff,20000/v.z,GPU_BLEND);
}
void race_scene(scene *s,race *game,unsigned frame)
{
    static race shot;
    race *r=game;
    if(r->replay || r->mode==READY) {
        shot=*game;r=&shot;
        if(r->replay)playback(r);
        else {spawn(r,0);r->car.gear=1;}
    }
    int c=r->course;
    vehicle_state *v=&r->car;
    car *p=r->cars;
    unsigned view=r->mode==READY || r->replay?0:r->camera;
    float yaw=view?v->yaw:r->replay?v->yaw:r->camera_yaw;
    float height=view==1?1.27f:view?.68f:2.43f;
    float behind=view==1?-.7f:view?-2:6.25f;
    road.horizon=view?103:92;
    road.lens=view?174:168;
    road.x=v->x-behind*gpu_sin(yaw);road.z=v->z-behind*gpu_cos(yaw);
    road.y=v->y+height;
    if((r->replay && !r->angle) || r->mode==READY) {
        bool grid=r->mode==READY;
        int anchor=((int)p->s/48)*48+24;
        patch a=road_at(r,anchor);
        float side=(anchor/48%2?1:-1)*6.f;
        road.x=grid?-4.9f:a.x+side*gpu_cos(a.yaw);
        road.z=grid?4.5f:a.z-side*gpu_sin(a.yaw);
        road.y=grid?v->y+1.98f:a.y+2.6f;
        yaw=atan2f(v->x-road.x,v->z-road.z);
        road.lens=grid?217:264;
        road.horizon=grid?66:109;
    }
    road.dirt=c==1?0:(int)clamp(p->s*.05f,0,20);
    road.stain=c==2?0xceff:0x8306;
    road.pitch=v->tilt;road.roll=v->bank;
    road.sn=gpu_sin(yaw);road.cs=gpu_cos(yaw);
    road.drift=(int)(yaw*82);
    road.skyline=(int)road.horizon+7;
    road.view=view;
    vec3 carpos=relative(v->x,v->y,v->z);
    if(!view) hero_setup(r,carpos.x,carpos.y,fmaxf(3,carpos.z),wrap(v->yaw-yaw));
    prepare_hud(r);
    scene_begin(s,INK);viewport(s,0,24,320,213);
    s->materials=rally_art[c];s->user=r;s->layer=road_layer;s->composite=finish_row;
    for(int y=24;y<213;y++)
        s->sky[y]=y<road.skyline?SKY_KEY:c==2?0x9417:c?0x9b85:0x4ae5;
    memset(road.line,0,sizeof road.line);
    vec3 prev={0},last={0};
    int start=((int)p->s/4-29)*4;
    if(start<-64)start=-64;
    for(int d=start;d<=p->s+116 && d<=stages[c].metres;d+=4){
        patch a=road_at(r,d);
        if(d<0)a.z=d;
        vec3 left=roadside(a,-a.width),right=roadside(a,a.width);
        if(d>start && (left.z>1 || right.z>1 || prev.z>1 || last.z>1))
            ribbon(prev,last,right,left,d-4);
        if(d>start && (c || (d>=580 && d<=632))) {
            patch b=road_at(r,d-4);
            if(d<=0)b.z=d-4;
            bank_faces(s,b,a,d-4,1,c);bank_faces(s,b,a,d-4,-1,c);
        }
        prev=left;last=right;
        if(d && (d>0 || d%12==0)){
            dressing(s,r,a,d,-1);dressing(s,r,a,d,1);
        }
    }
    int remaining=length(r)-(int)p->s;
    if(remaining<85) {
        patch a=road_at(r,length(r));
        for(int i=-1;i<=1;i+=2){
            vec3 t=roadside(a,(a.width+.4f)*i);
            if(t.z<=1.5f) continue;
            float f=road.lens/t.z;
            int x=160+t.x*f,y=road.horizon+t.y*f;
            rect(s,x-1,y-3*f,x+2,y,WHITE,20000/t.z,0);
            rect(s,x,y-3*f,x+f,y-2*f,INK,20000/t.z+1,0);
            rect(s,x,y-3*f,x+f*.5f,y-2.5f*f,WHITE,20000/t.z+2,0);
            rect(s,x+f*.5f,y-2.5f*f,x+f,y-2*f,WHITE,20000/t.z+2,0);
        }
    }
    ghost(s,r);
    if(!view && carpos.z>2 && r->quality && c!=1 && p->v>7 && !r->replay) {
        for(int i=0;i<18;i++){
            int t=(frame*3+i*13)%43;
            int x=160+(i%2?1:-1)*(26+t)+i%7;
            int y=hero.ground-t/2+i%8;
            rect(s,x,y,x+t/5+2,y+2,c?0xcfff:0xe532,6000,GPU_BLEND|GPU_DECAL);
        }
    }
}
