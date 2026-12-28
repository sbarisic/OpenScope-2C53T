// Two independent stretches can occupy a scanline across a switchback.
// Store reciprocal depth and station instead of a terrain framebuffer.
typedef struct { int16_t l,h; uint16_t z,d; } strip;
typedef struct {int16_t x,y,w,h;uint16_t z;int16_t tile;} prop;
static struct {
    prop objects[32];
    uint32_t foliage[213];
    int count,sun,blade,rev_x,rev_y,steer_x,steer_y;
    // The nearest bank is sufficient behind the two road ribbons.
    strip bank[240];
    strip line[240][2];
    float x,y,z,sn,cs,lens,horizon,pitch,roll,air;
    int drift,skyline,view,dirt;
    unsigned stain,damage,brake,sedan;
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
// The bumper camera is just 0.68 m above the road. At 1.2 m the
// projection can stop above row 212, particularly on an uphill grade.
// 0.5 m also leaves room for suspension travel and keeps 20000/z in range.
#define RALLY_NEAR 0.5f
static void ribbon(vec3 a,vec3 b,vec3 c,vec3 d,int metres,int bank)
{
    if(a.z<RALLY_NEAR && b.z<RALLY_NEAR && c.z<RALLY_NEAR && d.z<RALLY_NEAR)return;
    vec3 in[]={a,b,c,d};
    struct vertex { float x,y,q,d; } out[6];
    int n=0;
    float low=213,high=24;
    for(int i=0;i<4;i++) {
        vec3 p=in[i],q=in[(i+1)%4];
        float f=i<2?0:4,g=i==0 || i==3?0:4;
        for(int j=0;j<2;j++) {
            vec3 t=p;float dist=f;
            if(!j){if(p.z<RALLY_NEAR)continue;}
            else {
                if((p.z<RALLY_NEAR)==(q.z<RALLY_NEAR)) continue;
                float k=(RALLY_NEAR-p.z)/(q.z-p.z);
                t=(vec3){mixf(p.x,q.x,k),mixf(p.y,q.y,k),RALLY_NEAR};dist=mixf(f,g,k);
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
        {
            strip b={clamp(l+.5f,-16000,16000),clamp(h+.5f,-16000,16000),
                clamp(10000*iz,1,64000),clamp((metres+s/iz)*10,0,32000)};
            if(!bank)put_strip(road.line[y],b);
            else if(b.z>road.bank[y].z)road.bank[y]=b;
        }
    }
}
static void bank_faces(scene *s,patch a,patch b,int d,int side,int c)
{
    bool bridge=c==0 && d>=576 && d<632;
    if(!bridge && c!=2 && !(c==1 && side<0))return;
    float w=side*boundary(c,d,side);
    vec3 u=roadside(a,w),v=roadside(b,w);
    if((u.z<RALLY_NEAR && v.z<RALLY_NEAR) || (u.z>85 && v.z>85))return;
    bool post=u.z>=RALLY_NEAR;
    float ht=bridge?.82f:c==1?4.f:.65f;
    float hu=ht,hv=ht;
    if(c==1){hu+=gpu_sin(d*.43f);hv+=gpu_sin((d+4)*.43f);}
    // Each end is a vertical edge at constant Z. Clip the crossing edge
    // pair together, including the uneven cliff crest, before projection.
    if(!post || v.z<RALLY_NEAR) {
        float t=(RALLY_NEAR-u.z)/(v.z-u.z);
        vec3 cut={mixf(u.x,v.x,t),mixf(u.y,v.y,t),RALLY_NEAR};
        float h=mixf(hu,hv,t);
        if(!post){u=cut;hu=h;}else{v=cut;hv=h;}
    }
    float f=road.lens/u.z,g=road.lens/v.z;
    screen l={160+u.x*f,road.horizon+u.y*f,20000/u.z};
    screen r={160+v.x*g,road.horizon+v.y*g,20000/v.z};
    screen lt=l,rt=r;
    lt.y-=hu*f;rt.y-=hv*g;
    if(c==1){lt.x-=f*1.7f;rt.x-=g*1.7f;}
    if((l.x<=0 && r.x<=0) || (lt.x>=320 && rt.x>=320))return;
    int col=bridge?0x61e3:c==1?0x83a9:0xb5bc;
    if(c==1)col=tint(0xec89,0x5987,(d/4*19u)%23+3);
    triangle(s,l,r,lt,col,0);triangle(s,r,lt,rt,col+0x841,0);
    if(c==1 && f>6){
        screen mid=l,edge=r;
        mid.y=mixf(l.y,lt.y,.42f);mid.x=mixf(l.x,lt.x,.42f);
        edge.y=mixf(r.y,rt.y,.25f);edge.x=mixf(r.x,rt.x,.25f);
        mid.iz+=2;edge.iz+=2;
        triangle(s,l,mid,edge,tint(col,0x3926,20),GPU_DECAL);
    }
    if(post && (bridge || (c==2 && d%12==0))){
        rect(s,l.x-1,l.y-1.13f*f,l.x+2,l.y,bridge?0x4103:0xf9a4,l.iz+1,GPU_DECAL);
    }
    if(u.z<35){
        l=lt;r=rt;
        l.y-=.11f*f;r.y-=.11f*g;
        col=bridge?0xfda6:c==1?0xc4ec:0xffdf;
        triangle(s,l,r,lt,col,GPU_DECAL);triangle(s,r,lt,rt,col,GPU_DECAL);
    }
}
// Keep the nearest cutouts first. Saturated rows lose distant detail
// instead of expanding a whole scanline to the slower RGB transfer.
static void plant(vec3 t,float width,float height,int tile)
{
    if(t.z<1.6f || t.z>113)return;
    float f=road.lens/t.z;
    int w=f*width+.5f,h=f*height+.5f,x=160+t.x*f-w*.5f,y=road.horizon+t.y*f-h;
    if(x>=320 || x+w<=0 || y>=213 || y+h<24 || w<2 || h<2)return;
    int i=road.count,z=20000/t.z;
    if(i==32 && z<=road.objects[31].z)return;
    if(i==32)i--;else road.count++;
    while(i && road.objects[i-1].z<z){road.objects[i]=road.objects[i-1];--i;}
    road.objects[i]=(prop){x,y,w,h,z,tile};
}
static void dressing(race *r,patch a,int d,int side)
{
    int c=r->course;
    if(!c && d>=576 && d<632)return;
    if(c==1 && side<0)return;
    unsigned k=(unsigned)(d+100)*13+side*7;
    if(d%12==0) {
        float w=c==2?6.4f:a.width+2.25f;
        plant(roadside(a,w*side),c==1?3:4,c==1?4+k%3:7+k%5,8+(k/16)%2);
        if(k%3 || !r->quality)return;
        plant(roadside(a,(w+5)*side),5,8+k%4,9-(k/16)%2);
    } else if(d%20==0 && !c && (unsigned)d!=r->broken_sign) {
        plant(roadside(a,(a.width+.25f)*side),.9f,1.3f,7);
    } else if(r->quality) {
        int n=(d/4+19+(side>0?5:0))%23;
        float w=c==2?6:a.width+2.15f;
        bool bend=fabsf(a.k)>.022f;
        int tile=bend?(a.k<0?4:5):n<2?10:n==2?6:n==8 && !c?2:
                 c==2 && (n>18 || d>2190)?3:c==1 || c==2?1:0;
        if(tile==3)w+=5;
        plant(roadside(a,w*side),tile==3?6:bend?1.45f:tile==10?1.95f:2.6f,
              tile==3?5:tile==10?1.85f:bend?1.7f:1.28f,tile);
    }
}
static void forest(scene *s,packet *p,int y)
{
    for(uint32_t mask=road.foliage[y];mask && p->ready<132 && p->used<132;mask&=mask-1) {
#ifdef __GNUC__
        int i=__builtin_ctz(mask);
#else
        int i=0;
        while(!(mask&(1u<<i)))i++;
#endif
        prop a=road.objects[i];
        bool tree=a.tile==8 || a.tile==9;
        int u=tree?(a.tile-8)*16:a.tile%4*8,v=tree?0:16+a.tile/4*8;
        if(a.tile==10){u=24;v=0;}
        int du=(tree?4096:2048)/a.w;
        int ty=v+(y-a.y)*(tree?32:a.tile==10?16:8)/a.h;
        // Deep, softened tree shadows use checkerboard coverage. Their
        // depth is one step behind the trunk, never in front of it.
        if(tree && y>=a.y+a.h-a.h/32 && a.w>22 && p->ready<112)
            compact_bar(s,p,a.x,a.x+a.w*2,a.z-1,2|((y&1)<<7),0,du,0,0,0,0,1);
        compact_bar(s,p,a.x,a.x+a.w,a.z,tree?3:1,(u<<8)+du/2,du,ty<<8,
                    a.z<480?1792:1536,0,1,0);
    }
}
static void road_layer(scene *s,packet *p,int y,int front)
{
    if(y<24 || y>=213)return;
    if(front){if(!s->cheap)forest(s,p,y);return;}
    race *r=s->user;
    int phase=64|((y&1)<<7);
    // Fill the stage selector's open ground beyond the edge of the road.
    if(r->mode==READY && y>road.skyline && !road.line[y][0].z)
        compact_bar(s,p,0,320,1,2,road.drift*64,12288/(y-road.skyline+4),
                    262144/(y-road.skyline+4),1024,0,0,0);
    strip bank=road.bank[y];
    if(bank.z && !s->cheap){
        int w=bank.h-bank.l;
        if(w>0)compact_bar(s,p,bank.l,bank.h,bank.z,2|phase,0,32768/w,bank.d*219,
                           1024,180/w,0,0);
    }
    for(int j=1;j>=0;j--){
        strip a=road.line[y][j];
        int l=a.l,h=a.h,w=h-l,d=a.d/10;
        if(!a.z || w<1)continue;
        int m=stages[r->course].points[d/4].surface;
        int edge=w/24+1;
        unsigned shoulder=r->course==2?0xe73f:r->course?0xb4ca:0x8b66;
        if(!s->cheap && !j && w>53 && m!=WOOD && r->quality) {
            int du=32768/w;
            if(l>0)compact_bar(s,p,0,l,2,phase|2,-l*du,du,a.d*219,1250,-180/l,0,0);
            if(h<320)compact_bar(s,p,h,320,2,phase|2,0,du,a.d*219,1024,210/(320-h),0,0);
        }
        if(m==WOOD && !j){
            int water=tint(0x739b,0x1af1,(a.d*7u)%25);
            bar(s,p,0,320,3,water);
        }
        bar(s,p,l-edge,h+edge,a.z-1,shoulder);
        if(s->cheap || w<12){
            bar(s,p,l,h,a.z,m==WOOD?0x7ae6:m==ICE?0x957b:
                m==SNOW?0xc61d:m==TARMAC?0x526a:0xa48b);
            continue;
        }
        // Five repeats across the road. Match the mip switch to the new
        // footprint. All layers share a station-anchored UV origin, even
        // where the viewport clips most of the road off either side.
        int du=(40960+w/2)/w;
        int page=phase|(w>158?0:w>76?5:25);
        int v=a.d*256;
        int u=du/2+((a.d/32*13)&31)*256;
        int shade=m==MUD?96:m==SNOW?512:m==ICE?244:384;
        if(m==WOOD){
            // Each plank samples a separate grain row between dark seams.
            page=phase|1;
            du=2048/w;
            u=4096+du/2;
            shade=a.d%6==0?0:a.d%6==1?736:256+(a.d/6%3)*96;
            v=(8+a.d/6%8)*256;
        }else if(m==GRAVEL){
            if(r->course){page=phase|2;shade=1130;}
            else shade=(a.d/35)%5==1?224:480;
        }
        if(a.z<470 && shade<640 && m!=WOOD)shade=640;
        compact_bar(s,p,l,h,a.z,page,u,du,v,shade,190/w,0,0);
        if(m==TARMAC && d%17<4 && w>52 && !j)
            compact_bar(s,p,l+w/5,l+w/2,a.z+1,page,u+du*(w/5),du,v,736,0,0,1);
        if(w>32 && m!=WOOD) {
            if(m==TARMAC) {
                bar(s,p,l,l+edge/2,a.z+1,0xce39);bar(s,p,h-edge/2,h,a.z+1,0xce39);
            } else if(!j && w>60){
                // Tracks shade the same stones or ice as the base surface.
                // Vary their width gradually with distance, never frame time.
                int groove=w/35+w*abs(a.d%92-46)/1800;
                for(int k=3;k<=5;k+=2){
                    int x=w*k/8-groove;
                    compact_bar(s,p,l+x,l+x+2*groove,a.z+1,page,u+x*du,du,v,
                                shade-165,0,0,0);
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
#include "hud_font.h"
// Coverage is applied to the expanded LCD row, never to the indexed SPI stream.
// Tabular figures keep timers and cockpit dials steady as the digits change.
static inline int advance(unsigned i,int size)
{
    if(size==2)return i?hud_font_step_small[i-1]:6;
    if(size==3)return i?hud_font_step_large[i-1]:9;
    return 5*size;
}
static int label_width(const char *text,int size)
{
    int w=0;
    for(;*text;text++){
        unsigned ch=(uint8_t)*text;
        w+=advance(ch<128?hud_font_index[ch]:0,size);
    }
    return w;
}
static void label(uint16_t *p,int x,int y,int size,const char *str,unsigned color)
{
    if(y<0 || y>=(size==1?6:5*size))return;
    for(int step=0;*str && x<320;str++,x+=step) {
        unsigned ch=(uint8_t)*str;
        unsigned i=ch<128?hud_font_index[ch]:0;
        step=advance(i,size);
        if(!i)continue;
        int width;
        const uint8_t *row;
        if(size==1){width=4;row=hud_font_micro[i-1];}
        else if(size==2){width=10;row=hud_font_small[i-1];}
        else if(size==3){width=14;row=hud_font_large[i-1];}
        else if(size==7 && ch>='1' && ch<='3'){width=28;row=hud_font_count[ch-'1'];}
        else continue;
        row+=y*(width/2);
        for(int j=0;j<width;j++) {
            unsigned a=(row[j/2]>>((1-(j&1))*4))&15;
            if(a && (unsigned)(x+j)<320)
                p[x+j]=a==15?color:car_mix(color,p[x+j],(a*17+4)>>3);
        }
    }
}
static const char *names[]={"PINE RIDGE","COPPER PASS","FROST VALLEY"};
static const char *types[]={"KITE AWD","FINCH FWD","WMB 60E"};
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
        if(road.sedan && y>=179 && y<195){
            fill(p,8,121,INK);
            fill(p,8,11,AMBER);
            label(p,17,y-184,1,r->drift?"60E    V10   DRIFT":"60E    V10    RWD",WHITE);
        }
        label(p,9,y-207,2,"UP/DN",SOFT);label(p,70,y-207,2,types[r->model],WHITE);
        label(p,9,y-224,2,"L/R STAGE  TRIG MODE",SOFT);
        label(p,173,y-207,2,r->manual?"MAN":"AUTO",AMBER);
        if(y>=206 && y<235)fill(p,228,314,AMBER);
        label(p,271-label_width("OK GO",2)/2,y-216,2,"OK GO",INK);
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
            label(p,165,y-53,2,"DOWN TC",WHITE);label(p,266,y-53,2,toggle(r->tc && !r->drift),MINT);
            label(p,12,y-70,2,"MOVE BOX",WHITE);label(p,110,y-70,2,r->manual?"MAN":"AUTO",MINT);
            label(p,165,y-70,2,"PRM SFX",WHITE);label(p,266,y-70,2,toggle(!r->sound_off),MINT);
            label(p,12,y-87,2,"SEL GHOST",WHITE);label(p,110,y-87,2,toggle(r->ghost_visible),MINT);
            label(p,165,y-87,2,road.sedan?"R RACK":"RACK",WHITE);label(p,233,y-87,2,r->direct?"DIRECT":"SCALED",MINT);
            if(road.sedan) {
                label(p,12,y-106,2,"LEFT DRIFT",WHITE);
                label(p,120,y-106,2,toggle(r->drift),r->drift?AMBER:MINT);
                label(p,165,y-106,2,"TRIG QUIT",SOFT);
            } else label(p,12,y-106,2,"RIGHT RACK   TRIG QUIT",SOFT);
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
    if(y>=7 && y<17 && r->rate && !r->battery_warning) {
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
        if(y>=29 && y<55)fill(p,6,left+6+label_width(road.call,3),INK);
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
        if(*road.next && y>=57 && y<74)fill(p,6,20+label_width(road.next,2),INK);
        label(p,13,y-60,2,road.next,WHITE);
    }
    if(r->drift && r->mode==RACING && !r->replay && y>=57 && y<80) {
        bool sliding=r->slide_ticks>=10;
        int offset=(int)clamp(2*r->slip_degrees,-59,59);
        fill(p,186,315,INK);
        label(p,191,y-60,2,"DRIFT",sliding?AMBER:SOFT);
        if(sliding) {
            unsigned n=abs(r->slip_degrees);
            char angle[]={(char)('0'+n/10),(char)('0'+n%10),' ','D','E','G',0};
            label(p,251,y-60,2,angle,WHITE);
        }
        if(y>=74 && y<77) {
            fill(p,191,310,0x322a);
            fill(p,offset<0?250+offset:250,offset<0?250:251+offset,sliding?AMBER:SOFT);
        }
        if(y>=72)fill(p,250,251,WHITE);
    }
    if(r->split_age && !r->replay) {
        if(y>30 && y<53)fill(p,181,320,INK);
        label(p,187,y-37,2,road.split,r->delta>0?0xfd49:MINT);
    }
    label(p,8,y-219,3,road.speed,WHITE);label(p,60,y-222,2,"KM/H",SOFT);
    if(y>=214)fill(p,113,144,AMBER);
    char gear[]={r->car.gear<0?'R':(char)('0'+r->car.gear),0};
    label(p,121,y-219,3,gear,INK);
    // Angled LED segments, with a separate amber shift band before redline.
    if(y>=218 && y<=234)for(int j=0;j<16;j++) {
        int x=152+10*j+(234-y)/3;
        unsigned c=j>=13?0xfb07:j>=11?AMBER:MINT;
        bool lit=r->car.rpm>500*j;
        unsigned face=lit?c:car_mix(c,INK,6);
        if(y==218 || y==219)face=car_mix(WHITE,face,lit?10:4);
        if(y>=232)face=car_mix(face,INK,20);
        int blend=(234-y)%3;
        fill(p,x+1,x+8,face);
        p[x]=car_mix(INK,face,blend*11);
        p[x+8]=car_mix(face,INK,blend*11);
    }
}
// Round each channel independently. Two interleaved shades retain half
// steps in RGB565 without a temporal pattern or a second framebuffer.
static uint16_t sky_sample(unsigned a,unsigned b,int t,int round)
{
    int red=(int)(a>>11)*t+(int)(b>>11)*(256-t);
    int green=(int)((a>>5)&63)*t+(int)((b>>5)&63)*(256-t);
    int blue=(int)(a&31)*t+(int)(b&31)*(256-t);
    return (((red+round)>>8)<<11)|(((green+round)>>8)<<5)|((blue+round)>>8);
}

#include "windscreen.inc"
static void finish_row(const scene *s,uint16_t *p,unsigned y)
{
    const race *r=s->user;
    if(y>=24 && y<(unsigned)road.skyline) {
        const uint16_t *sky=r->course==2?winter_sky:r->course?copper_sky:pine_sky;
        int dy=(int)y-road.skyline+56;
        unsigned low=r->course==2?0xc439:r->course?0xfc89:0xff59;
        unsigned high=r->course==2?0x109:r->course?0x596f:0x1bf7;
        int t=(y-24)*256/(road.skyline-24);
        uint16_t bg[2]={sky_sample(low,high,t,64),sky_sample(low,high,t,192)};
        int sy=y-(road.skyline-43);
        // Unpack a single parallax layer per row. The sun touches at
        // most 67 columns, so leave the rest on a simple palette path.
        int shift=road.drift+(dy>35?road.drift/3:0);
        const uint16_t *tiles=dy<0?NULL:sky+16+dy*128;
        int halo=r->course==2?8:34;
        for(int x=0;x<320;x++)if(p[x]==SKY_KEY) {
            unsigned u=(x+shift)&511;
            unsigned n=tiles?(tiles[u>>2]>>(4*(u&3)))&15:0;
            unsigned c=n?sky[n]:bg[(x+y)&1];
            int dx=x-road.sun;
            if(abs(dx)<halo && abs(sy)<halo){
                int d=dx*dx+sy*sy;
                if(r->course!=2 && d<1156)c=car_mix(0xff11,c,(1156-d)/85);
                if(!n && d<56)c=car_mix(r->course==2?0xdedf:0xfffa,c,d<=40?32:2*(56-d));
            }
            p[x]=c;
        }
    }
    if(!road.view)hero_row(p,y);
    else if(road.view==3 && y>=24 && y<213) cockpit(r,p,y);
    else if(road.view==1 && y>=192 && y<213) bonnet(r,p,y-192);
    if(y>=24 && y<213 && r->mode==RACING) weather(r,p,y);
    hud(r,p,y);
    if(r->battery_warning && y<22) {
        fill(p,222,320,0xb804);label(p,231,y-7,2,"LOW BAT",WHITE);
    }
}

// Only one game owns the row compositor. Rebind every piece of lighting
// and projection state used by hero_setup when entering the city.
#include "city.h"
#include "runner.inc"
// This setup runs once per frame. Keep it outside race.o's fast .text.*,
// leaving the depth/composite loop in the zero-wait region.
#if defined(__GNUC__) && defined(__arm__)
__attribute__((section(".text_city_setup")))
#endif
void street_player(const city *v,float yaw)
{
    const race *r=&v->motor;
    road.horizon=95;road.lens=180;road.skyline=95;road.sedan=r->model==2;
    road.drift=(int)(r->camera_yaw*82);
    road.pitch=road.roll=road.air=0;
    road.damage=road.dirt=0;road.brake=r->braking;
    if(!v->driving){runner(v,yaw);return;}
    // The street camera stays behind the player. Keep the textured
    // rear and silhouette but omit the detailed rally loft and interior.
    hero_prepare(r,0,2.52f,7.2f,yaw);
    int base=r->model*4;
    float z=road.sedan?2.36f:2.06f;
    float roof=r->model==1?1.48f:1.39f;
    float rear=r->model==1?-1.23f:-.84f;
#define SV(x,y,z) ((body_point){x,y,z})
    body_face(base+3,32,SV(-.91f,.96f,-z),SV(.91f,.96f,-z),SV(.91f,.14f,-z),SV(-.91f,.14f,-z));
    body_face(base,31,SV(-.91f,.96f,-z),SV(.91f,.96f,-z),SV(.91f,.96f,-1.47f),SV(-.91f,.96f,-1.47f));
    body_face(12,28,SV(-.74f,roof,rear),SV(.74f,roof,rear),SV(.91f,.96f,-1.47f),SV(-.91f,.96f,-1.47f));
    body_face(base,32,SV(-.74f,roof,rear),SV(.74f,roof,rear),SV(.74f,roof,.6f),SV(-.74f,roof,.6f));
    for(int i=-1;i<=1;i+=2){
        float w=.91f*i,t=.74f*i;
        body_face(-0x1083,32,SV(.63f*i,.31f,-z+.23f),SV(w,.31f,-z+.23f),
                  SV(w,.01f,-z+.23f),SV(.63f*i,.01f,-z+.23f));
        body_face(base+1,26,SV(w,.96f,-z),SV(w,.96f,z),SV(w,.14f,z),SV(w,.14f,-z));
        body_face(12,23,SV(t,roof,rear),SV(t,roof,.6f),SV(w,.96f,1.34f),SV(w,.96f,-1.47f));
        if(fabsf(yaw)>.08f && yaw*i<0)
            for(int j=-1;j<=1;j+=2){
                float m=j*1.41f,b=i*.94f;
                body_face(13,28,SV(b,.74f,m-.37f),SV(b,.74f,m+.37f),SV(b,0,m+.37f),SV(b,0,m-.37f));
            }
    }
#undef SV
}
void street_row(uint16_t *pixels,int y){hero_row(pixels,y);}
void street_label(uint16_t *pixels,int x,int y,int size,const char *text,unsigned color)
{
    label(pixels,x,y,size,text,color);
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
    float height=view==3?1.19f:view==1?1.27f:view?.68f:2.43f;
    float behind=view==3?-.15f:view==1?-.7f:view?-2:6.25f;
    road.horizon=view==3?88:view?103:92;
    road.lens=view?174:168;
    road.x=v->x-behind*gpu_sin(yaw);road.z=v->z-behind*gpu_cos(yaw);
    road.y=v->y+height;
    if((r->replay && !r->angle) || r->mode==READY) {
        bool grid=r->mode==READY;
        int anchor=((int)p->s/48)*48+24;
        patch a=road_at(r,anchor);
        float side=(anchor/48%2?1:-1)*6.f;
        road.x=grid?-6.34f:a.x+side*gpu_cos(a.yaw);
        road.z=grid?5.51f:a.z-side*gpu_sin(a.yaw);
        if(grid && r->showcase){
            float angle=.855f+r->showcase*(6.2831853f/180);
            road.x=-8.4f*gpu_sin(angle);road.z=8.4f*gpu_cos(angle);
        }
        road.y=grid?v->y+2.23f:a.y+2.6f;
        yaw=atan2f(v->x-road.x,v->z-road.z);
        road.lens=grid?351:264;
        road.horizon=grid?54:109;
    }
    road.sedan=r->model==2;road.damage=v->damage/4;road.brake=r->braking;
    road.dirt=r->mode==READY?0:(int)clamp(r->soil*.0013f,0,23);
    road.stain=c==2?0xceff:0x8306;
    road.air=clamp(v->y-r->local_y,0,2);road.pitch=v->tilt;road.roll=v->bank;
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
    (void)frame;
    road.count=0;
    road.blade=(int)(gpu_cos((int)(r->elapsed%166)*.03785f)*122);
    float rev=(v->rpm/8200-.5f)*4.52f;
    road.rev_x=19*gpu_sin(rev);road.rev_y=-19*gpu_cos(rev);
    road.steer_x=64*gpu_sin(v->rack*3.4f);road.steer_y=64*gpu_cos(v->rack*3.4f);
    road.sun=240-(road.drift%380);
    memset(road.line,0,sizeof road.line);
    memset(road.bank,0,sizeof road.bank);
    vec3 prev={0},last={0};
    int start=((int)p->s/4-29)*4;
    if(start<-64)start=-64;
    for(int d=start;d<=p->s+116 && d<=stages[c].metres;d+=4){
        patch a=road_at(r,d);
        if(d<0)a.z=d;
        vec3 left=roadside(a,-a.width),right=roadside(a,a.width);
        if(d>start)ribbon(prev,last,right,left,d-4,0);
        if(d>start && (c || (d>=580 && d<=632))) {
            patch b=road_at(r,d-4);
            if(d<=0)b.z=d-4;
            bank_faces(s,b,a,d-4,1,c);bank_faces(s,b,a,d-4,-1,c);
        }
        // The outer bank extends another 9 m and can still be in front of
        // the camera when both road edges are behind it on a hairpin.
        if(d>start && d>4 && r->quality && c<2 && !(c==0 && d>576 && d<=632) &&
           (left.z>=RALLY_NEAR-9 || right.z>=RALLY_NEAR-9 ||
            prev.z>=RALLY_NEAR-9 || last.z>=RALLY_NEAR-9)) {
            int side=c?1:d/120%2?1:-1;
            patch b=road_at(r,d-4);
            vec3 u=roadside(b,side*(b.width+9)),v=roadside(a,side*(a.width+9));
            u.y+=c?5:-1.6f-gpu_sin((d-4)*.19f);
            v.y+=c?5:-1.6f-gpu_sin(d*.19f);
            ribbon(side<0?prev:last,u,v,side<0?left:right,d-4,1);
        }
        prev=left;last=right;
        if(d && (d>0 || d%12==0)){
            dressing(r,a,d,-1);dressing(r,a,d,1);
        }
    }
    memset(road.foliage,0,sizeof road.foliage);
    for(int i=0;i<road.count;i++){
        prop a=road.objects[i];
        for(int y=a.y<24?24:a.y;y<213 && y<a.y+a.h;y++)
            road.foliage[y]|=1u<<i;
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
}
