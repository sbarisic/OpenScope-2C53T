// The camera car is composited in RGB565 after indexed expansion. A single
// scanline of inverse depth keeps intersecting wheel, glass and wing panels
// ordered without reserving a second framebuffer.
typedef struct { float x,y,q,u,v; } corner;
typedef struct { float x,y,z; } body_point;
typedef struct {
    corner pt[4];
    int top,bottom,tex;
    unsigned shade;
} body_panel;
static struct {
#ifdef GPU_RALLY
    body_panel panels[224];
    screen footprint[4];
    uint32_t extra[240][6];
#else
    body_panel panels[32];
#endif
    int count,top,bottom,reflection,ground,center,radius,drop;
    float sn,cs,x,eye,distance,spin,roll;
    uint16_t z[320];
    uint32_t rows[240];
} hero;

static void body_face(int texture,unsigned shade,body_point a,body_point b,body_point c,body_point d)
{
    body_point points[]={a,b,c,d};
    if(hero.count>=(int)(sizeof hero.panels/sizeof *hero.panels))return;
    unsigned id=hero.count++;
    body_panel *p=hero.panels+id;
    p->top=240;p->bottom=0;p->tex=texture;p->shade=shade;
    for (int i=0;i<4;i++) {
        body_point k=points[i];
    #ifdef GPU_RALLY
        k.y+=road.pitch*k.z-road.roll*k.x;
        if (!road.sedan && texture!=13 && k.y>.35f) k.y+=.065f;
#endif
        float x=hero.x+k.x*hero.cs+k.z*hero.sn;
        float q=1/(hero.distance+k.z*hero.cs-k.x*hero.sn);
        float y=road.horizon+(hero.eye-k.y)*road.lens*q;
        float u=i==1 || i==2?1:-1,v=i<2?-1:1;
        if (texture>=0 && texture%4==1 && texture!=13 && a.x<0)u=-u;
        if (texture==13) {
            float t=hero.spin*u+hero.roll*v;
            v=hero.spin*v-hero.roll*u;u=t;
        }
        p->pt[i]=(corner){160+x*road.lens*q,y,q,(32+31.98f*u)*q,(16+15.99f*v)*q};
        if ((int)y<p->top) p->top=(int)y;
        if ((int)y>p->bottom) p->bottom=(int)y;
    }
    for (int j=p->top<0?0:p->top;j<=p->bottom && j<240;j++)
    {
#ifdef GPU_RALLY
        if(id>=32){hero.extra[j][id/32-1]|=1u<<(id%32);continue;}
#endif
        hero.rows[j]|=1u<<id;
    }
}

#ifdef GPU_RALLY
#include "sedan.inc"
#endif
static void hero_prepare(const race *r,float dx,float eye,float z,float yaw)
{
    hero.sn=gpu_sin(yaw);hero.cs=gpu_cos(yaw);
    hero.spin=gpu_cos(r->cars[0].s*2.85f);hero.roll=gpu_sin(r->cars[0].s*2.85f);
    memset(hero.rows,0,sizeof hero.rows);
#ifdef GPU_RALLY
    memset(hero.extra,0,sizeof hero.extra);
    for(int k=0;k<4;k++){
        float x=(k==0 || k==3)?-1.04f:1.04f;
        float d=(k<2?-1:1)*(road.sedan?2.45f:2.13f);
        float f=road.lens/(z+d*hero.cs-x*hero.sn);
        hero.footprint[k]=(screen){160+(dx+x*hero.cs+d*hero.sn)*f,
            road.horizon+(eye-road.pitch*d+road.roll*x+road.air)*f,0};
    }
#endif
    hero.count=0;hero.x=dx;hero.eye=eye;hero.distance=z;
    hero.top=r->mode==READY?44:r->mode==RACING?24:128;
    hero.bottom=r->mode==READY?203:r->mode==RACING || r->mode==COUNTDOWN?213:204;
    hero.reflection=(int)(yaw*28+road.drift*.13f);
    hero.center=160+dx*road.lens/z;
    hero.ground=road.horizon+eye*road.lens/z;
    hero.radius=(1.34f+1.6f*fabsf(hero.sn))*road.lens/z;
    hero.drop=(.24f+2.6f*eye/z)*road.lens/z;
}
static void hero_setup(const race *r,float dx,float eye,float z,float yaw)
{
    hero_prepare(r,dx,eye,z,yaw);
    int base=r->model*4;
    float roof=r->model==1?1.39f:r->model==2?1.18f:1.30f;
    float rear=r->model==1?-1.26f:-.85f;
    unsigned shade=!r->course && !road.skyline?19:32;
    #define V(X,Y,Z) ((body_point){X,Y,Z})
#ifdef GPU_RALLY
    if(r->model==2) {sedan_setup(r);return;}
#endif
    for (int i=-1;i<=1;i+=2) {
        float t=2.10f*i,h=.86f;
        body_face(base+(i>0?2:3),i<0 && r->braking?32:shade,
            V(-.96f,h,t),V(.96f,h,t),V(.96f,.12f,t),V(-.96f,.12f,t));
        body_face(base,shade,V(-.96f,h,t),V(.96f,h,t),V(.96f,.88f,i*1.35f),V(-.96f,.88f,i*1.35f));
        float a=i<0?rear:.50f;
        body_face(12,shade,V(-.74f,roof,a),V(.74f,roof,a),V(.89f,.88f,i*1.35f),V(-.89f,.88f,i*1.35f));
        float w=.96f*i;
        body_face(base+1,shade*26/32,V(w,.86f,-2.1f),V(w,.86f,2.1f),V(w,.12f,2.1f),V(w,.12f,-2.1f));
        body_face(-0x2125,shade,V(w,.88f,-1.35f),V(w,.88f,1.35f),V(w,.85f,1.35f),V(w,.85f,-1.35f));
        body_face(12,shade,V(.74f*i,roof,rear),V(.74f*i,roof,.5f),V(.89f*i,.88f,1.35f),V(.89f*i,.88f,-1.35f));
        for (int j=-1;j<=1;j+=2) {
            float m=j*1.32f,b=.985f*i;
            float travel=0;
#ifdef GPU_RALLY
            travel=r->car.wheel[(i>0)+2*(j<0)].travel;
#endif
            body_face(13,shade,V(b,.73f+travel,m-.37f),V(b,.73f+travel,m+.37f),
                      V(b,travel-.01f,m+.37f),V(b,travel-.01f,m-.37f));
            // Exposed tread below the splitter.
            body_face(-0x1083,32,V(.70f*i,.30f,m+j*.28f),V(b,.30f,m+j*.28f),
                      V(b,.02f,m+j*.28f),V(.70f*i,.02f,m+j*.28f));
        }
        body_face(-0x20e5,32,V(.61f*i,1.1f,-2),V(.69f*i,1.1f,-2),V(.69f*i,.83f,-2),V(.61f*i,.83f,-2));
        body_face(-0x18e6,32,V(i,1.14f,-2.19f),V(i,1.14f,-1.84f),V(i,.98f,-1.84f),V(i,.98f,-2.19f));
    }
    body_face(base,shade,V(-.74f,roof,rear),V(.74f,roof,rear),V(.74f,roof,.5f),V(-.74f,roof,.5f));
    body_face(base,shade,V(-1,1.13f,-2.18f),V(1,1.13f,-2.18f),V(1,1.13f,-1.87f),V(-1,1.13f,-1.87f));
    int wing=r->model==0?0xc0e3:r->model==1?0x07d6:0xfcc1;
    body_face(-wing,shade,V(-1,1.13f,-2.18f),V(1,1.13f,-2.18f),V(1,1.04f,-2.18f),V(-1,1.04f,-2.18f));
#ifdef GPU_RALLY
    for (int i=-1;i<=1;i+=2)
        body_face(-0x2084,32,V(.67f*i,.38f,-1.7f),V(i,.38f,-1.7f),V(i,.04f,-1.7f),V(.67f*i,.04f,-1.7f));
#endif
    #undef V
}

// Inlined here because these operations sit on the critical path between
// SPI and LCD transfers. Both inputs are packed RGB565, weight is 0..32.
static inline uint16_t car_mix(unsigned a,unsigned b,unsigned weight)
{
    a=(a|(a<<16))&0x07e0f81f;
    b=(b|(b<<16))&0x07e0f81f;
    unsigned mix=((a*weight+b*(32-weight))>>5)&0x07e0f81f;
    return mix|(mix>>16);
}

#if defined(__GNUC__) && defined(__arm__) && !defined(__clang__)
__attribute__((optimize("O3")))
#endif
static void hero_row(uint16_t *pixels,int y)
{
    if (y<hero.top || y>=hero.bottom) return;
#ifdef GPU_RALLY
    int left=320,right=0;
    for(int k=0;k<4;k++){
        screen a=hero.footprint[k],b=hero.footprint[(k+1)%4];
        if((a.y>y)==(b.y>y))continue;
        int x=a.x+(b.x-a.x)*(y-a.y)/(b.y-a.y);
        if(x<left)left=x;
        if(x>right)right=x;
    }
    for(int x=left<0?0:left;x<right && x<320;x++){
        int edge=(x-left)<(right-x)?x-left:right-x;
        pixels[x]=car_mix(0x0001,pixels[x],edge>6?24:edge*4);
    }

#else
    int dy=y-hero.ground;
    if (abs(dy)<hero.drop) {
        int width=hero.radius*sqrtf(1-(float)(dy*dy)/(hero.drop*hero.drop));
        int l=hero.center-width,h=hero.center+width;
        for (int x=l<0?0:l;x<h && x<320;x++) {
            int edge=width-abs(x-hero.center);
            pixels[x]=car_mix(0x0001,pixels[x],edge>6?22:edge*3);
        }
    }
#endif
    unsigned mask=hero.rows[y];
#ifdef GPU_RALLY
    unsigned bits=mask;
    for(int k=0;k<6;k++)bits|=hero.extra[y][k];
    if(!bits)return;
#else
    if(!mask)return;
#endif
    memset(hero.z,0,sizeof hero.z);
    for(unsigned group=0;group<(unsigned)hero.count;group+=32) {
#ifdef GPU_RALLY
        if(group)mask=hero.extra[y][group/32-1];
#endif
        for (;mask;mask&=mask-1) {
#ifdef __GNUC__
            unsigned j=__builtin_ctz(mask);
#else
            unsigned j=0;
            while (!(mask&(1ull<<j))) j++;
#endif
            const body_panel *p=&hero.panels[group+j];
            corner ends[2];
            int n=0;
            for (int k=0;k<4 && n<2;k++) {
                corner a=p->pt[k],b=p->pt[(k+1)%4];
                if ((a.y<=y+.5f)==(b.y<=y+.5f)) continue;
                float t=(y+.5f-a.y)/(b.y-a.y);
                ends[n++]=(corner){a.x+t*(b.x-a.x),0,a.q+t*(b.q-a.q),
                                  a.u+t*(b.u-a.u),a.v+t*(b.v-a.v)};
            }
            if (n!=2) continue;
            corner a=ends[0],b=ends[1];
            if (a.x>b.x) { a=ends[1];b=ends[0]; }
            int l=(int)clamp(a.x+.5f,0,320),h=(int)clamp(b.x+.5f,0,320);
            if (l && l-.5f==a.x) l--;
            if (h && h-.5f==b.x) h--;
            if (l>=h) continue;
            float scale=1/(b.x-a.x),dq=(b.q-a.q)*scale,du=(b.u-a.u)*scale,dv=(b.v-a.v)*scale;
            float f=l+.5f-a.x,q=a.q+f*dq;
            // The narrow metallic facets have constant albedo. Skip all
            // reciprocal UV work and colour conversion inside their pixel loop.
            if(p->tex<0){
                unsigned c=(unsigned)-p->tex;
                if(p->shade!=32)c=car_mix(c,0,p->shade);
                for(;l<h;l++,q+=dq){
                    unsigned depth=(unsigned)(q*65536);
                    if(depth<=hero.z[l])continue;
                    pixels[l]=c;hero.z[l]=depth;
                }
                continue;
            }
            float uq=a.u+f*du,vq=a.v+f*dv;
            const int tex=p->tex;
            const uint16_t *map=paintwork[tex==15?12:tex];
#ifdef GPU_RALLY
            bool hires=road.sedan && tex>=9 && tex<=11;
            if(hires)map=coach[tex-9];
            if(road.sedan && (tex==8 || tex==12 || tex==13 || tex==15))
                map=sedan_skin[tex==8?0:tex==15?3:tex-11];
#endif
            const bool env=tex==15 || tex==12 || (tex>=0 && !(tex&3));
            unsigned shade=p->shade;
            // Recompute reciprocal every 12 pixels. Q8 UV, Q16 reciprocal depth.
            while (l<h) {
                int m=h-l>12?12:h-l;
                float inv=256/q;
                int u=uq*inv,v=vq*inv;
                uq+=m*du;vq+=m*dv;
                inv=256/(q+m*dq);
                int su=(int)(uq*inv-u)/m,sv=(int)(vq*inv-v)/m;
                for (int i=0;i<m;i++,l++,q+=dq,u+=su,v+=sv) {
                    unsigned depth=(unsigned)(q*65536);
                    if (depth<=hero.z[l]) continue;
                    unsigned tx=(unsigned)u>>8,ty=(unsigned)v>>8;
                    if (tex==13 && (tx>=64 || ty>=32)) continue;
                    unsigned idx=(ty&31)*64+(tx&63);
#ifdef GPU_RALLY
                    if(hires)idx=(((unsigned)v>>7)&63)*128+(((unsigned)u>>7)&127);
#endif
                    unsigned c=map[idx];
                    if (!c) continue;
                    if (env) {
                        unsigned ref=paintwork[14][(ty&31)*64+((tx+hero.reflection)&63)];
                        c=car_mix(c,ref,tex==12 || tex==15?22:28);
                    }
#ifdef GPU_RALLY
                    if(road.brake && ty<14 && ((tex>=0 && tex<12 && (tex&3)==3) ||
                       (road.sedan && tex==9 && tx<4)) && (c&0xf800)>=0xa000 && (c&0x07e0)<0x0440)
                        c=car_mix(0xfc89,c,16);
                    if(road.damage && tex>=0 && tex<12 && (tex&3) && (idx*91%133)<road.damage && ty>9)
                        c=car_mix(0x630e,c,16);
                    if(road.dirt && tex<12 && (tex&3) && ty>17 && ty<32 &&
                       ((idx*997+ty*83+tx*13)%53)<(unsigned)road.dirt)
                        c=car_mix(c,road.stain,17);
#endif
                    pixels[l]=shade==32?c:car_mix(c,0,shade);
                    hero.z[l]=depth;
                }
            }
        }
    }
}
