#include "raster.h"
#include <string.h>
#include <math.h>
#include "phase.h"

uint16_t tint(uint16_t a,uint16_t b,unsigned f)
{
    unsigned v=(a|((unsigned)a<<16))&0x07e0f81f;
    unsigned w=(b|((unsigned)b<<16))&0x07e0f81f;
    unsigned mix=((v*f+w*(32-f))>>5)&0x07e0f81f;
    return mix|(mix>>16);
}

void viewport(scene *s,int l,int t,int r,int b)
{
    s->left=l<0?0:l;s->right=r>320?320:r;
    s->top=t<0?0:t;s->bottom=b>240?240:b;
}

void scene_begin(scene *s,uint16_t clear)
{
    s->indexed=s->cheap=false; s->materials=s->verge=NULL; s->retries=s->active_peak=0;
    s->layer_clears_from=HEIGHT;
    s->layer=NULL;s->composite=NULL;
    viewport(s,0,0,WIDTH,HEIGHT);
    s->next_bucket=s->num=s->live=s->skipped=s->peak=s->commands=0;
    for (unsigned i=0;i<HEIGHT;i++) { s->first[i]=0;s->sky[i]=clear; }
    for (unsigned i=0;i<64;i++)
        s->atlas[i]=i<16?((i&4)?0x0f0f:0xf0f0):0xffff;
}

static int ceiling(float x)
{
    int n=(int)x;
    return n+(x>n);
}

// One active entry and one span per row for solid axis-aligned quads.
// Reserve a CPU-only flag in the low byte, never submitted to the FPGA.
enum { SOLID_RECT=128 };
void triangle(scene *s,screen a,screen b,screen c,uint16_t color,unsigned style)
{
    // Round edge intersections to pixel centres. Reject non-finite/outlandish
    // projections before the integer conversion, including on the host.
    screen v[3]={a,b,c};
    for (unsigned i=0;i<3;i++)
        if (!(fabsf(v[i].x)<65536 && fabsf(v[i].y)<65536 &&
              v[i].iz>0 && v[i].iz<=65535)) { s->skipped++;return; }
    if ((b.x-a.x)*(c.y-a.y)==(b.y-a.y)*(c.x-a.x)) return;
    if (a.y>b.y) {screen t=a;a=b;b=t;}
    if (b.y>c.y) {screen t=b;b=c;c=t;}
    if (a.y>b.y) {screen t=a;a=b;b=t;}
    int top=ceiling(a.y-.5f),bottom=ceiling(c.y-.5f);
    if (top<s->top) top=s->top;
    if (bottom>s->bottom) bottom=s->bottom;
    if (top>=bottom) return;
    if (s->num>=MAX_TRIS) {s->skipped++;return;}
    s->tris[s->num]=(primitive){{a,b,c},color,style&~SOLID_RECT,s->first[top],bottom,{{0}}};
    s->first[top]=++s->num;
}

void face(scene *s,vec3 a,vec3 b,vec3 c,float horizon,uint16_t color,unsigned style)
{
    // Clip in view space before projecting. Positive z points forward.
    vec3 in[3]={a,b,c};
    screen p[4];
    int n=0;
    for (unsigned i=0;i<3;i++) {
        vec3 u=in[i],v=in[(i+1)%3];
        if (u.z>=1) p[n++]=(screen){160+168*u.x/u.z,horizon-168*u.y/u.z,65000/u.z};
        if ((u.z>=1)!=(v.z>=1)) {
            float k=(1-u.z)/(v.z-u.z);
            p[n++]=(screen){160+168*(u.x+k*(v.x-u.x)),horizon-168*(u.y+k*(v.y-u.y)),65000};
        }
    }
    for (int i=2;i<n;i++) triangle(s,p[0],p[i-1],p[i],color,style|GPU_DEPTH_SLOPE);
}

void rect(scene *s,int l,int t,int r,int b,uint16_t color,float depth,unsigned style)
{
    if (r<l) {int tmp=l;l=r;r=tmp;}
    if (b<t) {int tmp=t;t=b;b=tmp;}
    screen a={l,t,depth},c={r,b,depth};
    if (!(style&~(GPU_BLEND|GPU_NO_WRITE))) {
        if (l>=s->right || r<=s->left) return;
        unsigned n=s->num;
        triangle(s,a,(screen){r,t,depth},c,color,style);
        if (s->num!=n) s->tris[n].style|=SOLID_RECT;
        return;
    }
    triangle(s,a,(screen){r,t,depth},c,color,style);
    triangle(s,c,(screen){l,b,depth},a,color,style);
}

// Encode the command prefix normally, then advance over known zero
// padding in blocks. The reference path still consumes all 320 words
// including padding, so corrupt tails cannot pass unnoticed.
typedef struct { uint16_t part[4][16]; } zero_block;
static inline unsigned advance_zeros(const zero_block *z,unsigned crc)
{
    return z->part[0][crc&15]^z->part[1][(crc>>4)&15]^
           z->part[2][(crc>>8)&15]^z->part[3][crc>>12];
}
static uint16_t wire_crc(const packet *p,unsigned words)
{
    static uint16_t hi[256],lo[256];
    static zero_block block16,block64;
    if (!hi[1]) {
        for (unsigned i=0;i<256;i++) {
            uint16_t x=i<<8;
            for (int k=0;k<16;k++) {
                x=(x<<1)^((x&0x8000)?0x1021:0);
                if (k==7) lo[i]=x;
            }
            hi[i]=x;
        }
        for (unsigned k=0;k<4;k++) for (unsigned v=0;v<16;v++) {
            unsigned x=v<<(4*k);
            for (unsigned j=1;j<=64;j++) {
                x=hi[x>>8]^lo[x&255];
                if (j==16) block16.part[k][v]=x;
            }
            block64.part[k][v]=x;
        }
    }
    unsigned crc=0;
    words=(words+15)&~15u;
    for (unsigned i=0;i<words;i++) {
        unsigned idx=crc^p->data[i];
        crc=hi[idx>>8]^lo[idx&255];
    }
    for (unsigned i=(320-words)/64;i;i--) crc=advance_zeros(&block64,crc);
    for (unsigned i=((320-words)%64)/16;i;i--) crc=advance_zeros(&block16,crc);
    return crc;
}

static bool emit(packet *p,unsigned a,unsigned b,unsigned c,unsigned d)
{
    unsigned i=p->used;
    if (i>=316) return false;
    p->data[i]=a;p->data[i+1]=b;p->data[i+2]=c;p->data[i+3]=d;
    p->used=i+4;
    return true;
}

// A crowded grid can cover the same few columns with dozens of facets.
// For dense opaque packets only, retain the clear and every span winning
// at least one depth test. Keep the original order and DMA spacing.
// Discarding whole hidden spans preserves tie order and the full Z buffer.
static bool compact_opaque(packet *p)
{
    if (p->data[0]!=0x8000 || p->data[1]!=WIDTH-1 || p->data[2]) return false;
    uint8_t owner[WIDTH]={0},visible[80]={0};
    for (unsigned i=0;i<p->used;i+=4) {
        const uint16_t *d=p->data+i;
        if (!d[0]) continue;
        if ((d[0]&0xfe00)!=0x8000 || (d[1]&0x8000) || (i && !d[2]))
            return false;
        for (unsigned x=d[0]&511;x<=(d[1]&511);x++)
            if (d[2]>=p->data[4*owner[x]+2]) owner[x]=i/4;
    }
    for (unsigned x=0;x<WIDTH;x++) visible[owner[x]]=1;
    unsigned n=p->used;
    p->used=p->ready=0;
    for (unsigned i=0;i<n;i+=4) {
        if (i && !visible[i/4]) continue;
        uint16_t *d=p->data+i;
        unsigned l=d[0],r=d[1]&511;
        p->used=p->ready;
        emit(p,l,r,d[2],d[3]);
        p->ready=p->used+4*((r-(l&511)+3)/64);
        for (unsigned j=p->used;j<p->ready;j++) p->data[j]=0;
    }
    if (n>p->used) memset(p->data+p->used,0,(n-p->used)*sizeof(uint16_t));
    return p->ready<n;
}

static bool span(packet *p,unsigned l,unsigned r,unsigned z,unsigned rgb,unsigned style,unsigned row)
{
    if (l>=r || r>320) return false;
    // Paired mesh triangles often form a single flat span. Combine
    // touching edges only when the two commands are interchangeable.
    if (!style && z && p->used>=4) {
        uint16_t *d=p->data+p->used-4;
        if ((d[0]&0xfe00)==0x8000 && !(d[1]&0x8000) && d[2]==z && d[3]==rgb) {
            unsigned start=d[0]&511,end=(d[1]&511)+1;
            if (start==r || end==l) {
                unsigned lo=start==r?l:start,hi=start==r?end:r;
                unsigned ready=p->used+4*((hi-lo+2)/64);
                if (ready<=316) {
                    d[0]=0x8000|lo;
                    d[1]=hi-1;
                    p->ready=ready;
                    return true;
                }
            }
        }
    }
    if (p->used<p->ready) p->used=p->ready;
    unsigned blocks=(r-l+66)/64;
    if (p->used+4*blocks>316) {
        if (!compact_opaque(p) || p->ready+4*blocks>316) return false;
        p->used=p->ready;
    }
    if (!emit(p,0x8000|(style&0x7e00)|l,((style&GPU_SHADED)?0x8000:0)|((row&63)<<9)|(r-1),z,rgb)) return false;
    p->ready=p->used+4*(blocks-1);
    return true;
}

// Zero is the unconditional clear operation. Never quantize distant
// geometry into a clear, even at the far end of an interpolated span.
static unsigned depth_word(float z)
{
    return z<1?1:z>65535?65535:(unsigned)z;
}

#include "mesh.inc"
#include "lighting.inc"

static screen edge(screen a,screen b,float y)
{
    float k=(y-a.y)/(b.y-a.y);
    return (screen){a.x+(b.x-a.x)*k,y,a.iz+(b.iz-a.iz)*k};
}

static void polygon(scene *s,packet *p,const primitive *t,unsigned row)
{
    if (t->style&SOLID_RECT) {
        int l=t->v[0].x,r=t->v[2].x;
        if (l<s->left) l=s->left;
        if (r>s->right) r=s->right;
        if (l<r && !span(p,l,r,depth_word(t->v[0].iz),t->rgb,t->style,0)) s->skipped++;
        return;
    }
    float y=row+.5f;
    screen a=t->v[0],b=t->v[1],c=t->v[2];
    screen left=edge(a,c,y),right=y<b.y?edge(a,b,y):edge(b,c,y);
    bool swapped=left.x>right.x;
    if (swapped) {screen temp=left;left=right;right=temp;}
    int l=ceiling(left.x-.5f),r=ceiling(right.x-.5f);
    if (l<s->left) l=s->left;
    if (r>s->right) r=s->right;
    if (l>=r) return;
    if (t->style&GPU_SHADED) {
        if (s->cheap) {
            if (!span(p,l,r,depth_word(a.iz),(uint16_t)t->uv[0][0],0,0)) s->skipped++;
        } else lit_line(s,p,t,y,left,right,l,r,swapped);
        return;
    }
    if (t->style&GPU_INDEXED) {
        material_line(s,p,t,y,left,right,l,r,swapped);
        return;
    }
    unsigned v=row;
    if (t->style&(GPU_TEXTURE|GPU_MASK)) {
        float w=right.x-left.x;
        unsigned du=w<1?4096:(unsigned)(4096/w);
        if (!emit(p,0x4000,(unsigned)((l+.5f-left.x)*du),du,0)) {s->skipped++;return;}
        v=(t->style&48)|((unsigned)(16*(y-a.y)/(c.y-a.y))&15);
    }
    // Constant reciprocal depth for small spans. Subdivide long tilted ones.
    float dz=(right.iz-left.iz)/(right.x-left.x);
    if (t->style&GPU_DEPTH_SLOPE) {
        // Evaluate both covered endpoints. Integer division towards zero
        // prevents signed steps from overshooting at either end.
        unsigned first=depth_word(left.iz+dz*(l+.5f-left.x));
        unsigned last=depth_word(left.iz+dz*(r-.5f-left.x));
        int step=r-l>1?((int)last-(int)first)/(r-l-1):0;
        if (!emit(p,0x6000,0,(uint16_t)step,0) ||
            !span(p,l,r,first,t->rgb,t->style,v)) s->skipped++;
        return;
    }
    int step=fabsf(right.iz-left.iz)>256?32:320;
    for (;l<r;l+=step) {
        int end=l+step<r?l+step:r;
        float z=left.iz+dz*((l+end)*.5f-left.x);
        if (!span(p,l,end,depth_word(z),t->rgb,t->style,v)) {s->skipped++;return;}
    }
}

// UV is Q8.8. The ramp coordinate is Q3.8, clipped in lockstep with U.
// Both endpoints must remain inside the 128-entry physical palette.
// GPU 2.2 packs horizontal UV and a signed light gradient in one setup.
// Interpolate in screen space after clipping. No light accumulator wrap:
// quantize the first value, then constrain the step at the other end.
void compact_bar(scene *s,packet *p,int l,int r,unsigned depth,unsigned page,
                 int u,int du,int v,int light,int step,unsigned cutout,unsigned coverage)
{
    if (r>WIDTH) r=WIDTH;
    if (l<0) { u-=l*du;light-=l*step;l=0; }
    if (l>=r) return;
    light=light<0?0:light>2016?2016:(light+16)&~31;
    step=step>15?15:step< -16?-16:step;
    int n=r-l-1;
    if (light+step*n<0) step=-light/n;
    if (light+step*n>2047) step=(2047-light)/n;
    unsigned packed=(light<<5)|(((unsigned)v>>3)&992)|(step&31);
    if (!s->materials || page>255 || (page&12)==12 ||
        !emit(p,(coverage?0x7300:0x7200)|page,u,du,packed) ||
        !span(p,l,r,depth,0,GPU_INDEXED|(cutout?GPU_MASK:0),0)) s->skipped++;
}

void material_bar(scene *s,packet *p,int l,int r,unsigned depth,unsigned page,
                  int u,int du,int v,int light,int step)
{
    if (r>WIDTH) r=WIDTH;
    if (l<0) { u-=l*du;light-=l*step;l=0; }
    if (l>=r) return;
    int end=light+(r-l-1)*step;
    if (!s->materials || (page>3 && (page<64 || page>=256 || (page&12)==12)) || (unsigned)light>=2048 || (unsigned)end>=2048 ||
        !emit(p,page>3?0x7100:0x7000,page,light,step) || !emit(p,0x4000,u,du,v) ||
        !span(p,l,r,depth,0,GPU_INDEXED,0)) s->skipped++;
}

void encode_line(scene *s,packet *p,unsigned row)
{
    memset(p,0,sizeof *p);
    if (row>=HEIGHT) return;
    s->cheap=false;
    if (!s->layer || row<s->layer_clears_from) span(p,0,320,0,s->sky[row],0,0);
    // Seed textures in otherwise idle clear cycles. Each of the four
    // atlases gets one row per scan for the first 16 lines.
    if (row<16)
        for (unsigned i=row;i<64;i+=16) emit(p,0x2000,i,s->atlas[i],0);

    unsigned n=0;
    for (unsigned i=0;i<s->live;i++) {
        unsigned idx=s->active[i];
        if (s->tris[idx].bottom>row) s->active[n++]=idx;
    }
    // Advance skipped scanlines too. Keep spans that started in a
    // repeated row and still cover the current sample, in draw order.
    while (s->next_bucket<=row) {
        for (unsigned j=s->first[s->next_bucket++];j;j=s->tris[j-1].next) {
            if (s->tris[j-1].bottom<=row) continue;
            if (n==MAX_ACTIVE) { s->skipped++;break; }
            s->active[n++]=j-1;
        }
    }
    s->live=n;
    unsigned before=s->skipped;
    if (n>s->active_peak) s->active_peak=n;
    // The active list advances once. Keep the unsubmitted packet private
    // until the layer, cars, ghost and overlays all fit together.
    unsigned prefix=p->used,ready=p->ready;
retry:
    if (s->layer) s->layer(s,p,row,0);
    // Bound the sort work and leave opaque triangles in submission order.
    uint16_t blend[32];
    unsigned count=0;
    for (unsigned i=0;i<n;i++) {
        unsigned idx=s->active[i];
        const primitive *t=&s->tris[idx];
        if (s->cheap && (t->style&GPU_DECAL)) continue;
        if (!(t->style&GPU_BLEND)) {polygon(s,p,t,row);continue;}
        if (count==32) {s->skipped++;continue;}
        unsigned at=count++,key=blend_key(t);
        while (at && blend_key(&s->tris[blend[at-1]])>key) {
            blend[at]=blend[at-1];
            at--;
        }
        blend[at]=idx;
    }
    // Reserve room for overlays before adding blends or glyphs.
    if (p->ready>208 && s->layer) compact_opaque(p);
    for (unsigned i=0;i<count;i++) polygon(s,p,&s->tris[blend[i]],row);
    if (s->layer) s->layer(s,p,row,1);
    if (s->materials && !s->cheap && (s->skipped>before || p->ready>284 || p->used>284)) {
        s->cheap=true;s->retries++;s->skipped=before;
        memset(p->data+prefix,0,(320-prefix)*sizeof *p->data);
        p->used=prefix;p->ready=ready;
        goto retry;
    }
    if (p->ready>s->peak) s->peak=p->ready;
    if (p->used>s->peak) s->peak=p->used;
    s->commands+=p->used;
    p->check=wire_crc(p,p->used);
}

bool reference(const packet *p,uint16_t *dst,uint16_t *tex)
{
    uint16_t dr=0,dg=0,db=0;
    bool coverage=false;
    unsigned page=0,light=0,filter=0; int step=0;
    uint16_t depth[320]={0},origin=0,du=256,v0=0,dv=0,dz=0;
    for (unsigned j=0;j<320;j+=4) {
        unsigned a=p->data[j],b=p->data[j+1],z=p->data[j+2],c=p->data[j+3];
        if (j==316 && a) return false;
        if (!a) continue;
        if (a==0x4000) {origin=b;du=z;v0=c;continue;}
        if (a==0x5000) {dr=b;dg=z;db=c;continue;}
        if (a==0x6000) {dv=b;dz=z;continue;}
        if ((a&0xfe00)==0x7200 && (a&12)!=12) {
            coverage=(a&256)!=0;
            origin=b;du=z;v0=((c>>5)&31)<<8;dv=0;
            page=a&3;filter=(a>>2)&63;light=(c>>10)<<5;
            step=(int)(c&15)-(int)(c&16);continue;
        }
        if (((a==0x7000 && b<4) || (a==0x7100 && b<256 && (b&12)!=12)) && z<2048) {
            coverage=false;page=b&3;filter=b>>2;light=z;step=(int16_t)c;continue;
        }
        if (a==0x3100 && b<128) {tex[TEX_PALETTE+b]=z;continue;}
        if (a==0x1000 && b<1024) {tex[64+b]=z;continue;}
        if (a==0x3000 && b<16) {tex[TEX_PALETTE+b]=z;continue;}
        if (a==0x2000 && b<64) {tex[b]=z;continue;}
        if (!(a&0x8000) || (a&511)>(b&511) || (b&511)>=320) return false;
        uint16_t u=origin,v=v0;
        uint16_t red=(c&0xf800)|1024,green=((c&0x07e0)<<5)|512,blue=((c&31)<<11)|1024;
        for (unsigned x=a&511;x<=(b&511);x++,u+=du,v+=dv,z=(z+((a&GPU_DEPTH_SLOPE)?dz:0))&65535) {
            if (b&0x8000) {
                c=(red&0xf800)|((green>>5)&0x7e0)|(blue>>11);
                red+=dr;green+=dg;blue+=db;
            }
            unsigned bit=(tex[(b>>9)&63]>>(u>>8&15))&1;
            if (a&GPU_INDEXED) {
                if (coverage && (x&1)==(filter>>5)) continue;
                unsigned tx=(u>>8)&31,ty=(v>>8)&31;
                if (filter&3) {
                    tx=(tx>>(filter&3))+((filter&4)<<2);
                    ty=(ty>>(filter&3))+((filter&8)<<1);
                }
                unsigned k=ty*32+tx;
                unsigned index=tex[64+page*256+k/4]>>(4*(k%4))&15;
                bit=index!=0;
                unsigned intensity=light+step*(x-(a&511));
                if (intensity>=2048) return false;
                unsigned ramp=intensity>>8,odd=(filter>>5)&1;
                if ((filter&16) && ramp<7 && ((intensity>>6)&3)>2*((x&1)^odd)+odd) ramp++;
                c=tex[TEX_PALETTE+16*ramp+index];
            }
            if ((z && z<depth[x]) || ((a&GPU_MASK)&&!bit)) continue;
            unsigned src=(a&GPU_TEXTURE)&&!(a&GPU_INDEXED)&&!bit?((c&0xf7de)>>1):c;
            if (a&GPU_BLEND) src=((src&0xf7de)>>1)+((dst[x]&0xf7de)>>1);
            dst[x]=src;
            if (!(a&GPU_NO_WRITE)) depth[x]=z;
        }
    }
    return wire_crc(p,320)==p->check;
}

void backdrop(scene *s)
{
    scene_begin(s,0);
    for (unsigned y=0;y<240;y++)
        s->sky[y]=y<132?tint(0x8074,0x0846,y*32/132):tint(0x2108,0x1004,(y-132)*32/108);
}

void demo(scene *s,unsigned tick)
{
    backdrop(s);
    // 248 turns per loop, phase discontinuity below 0.00005 radians.
    float t=.03f*(tick%51941);
    vec3 v[8];
    float co=gpu_cos(t),si=gpu_sin(t);
    for (unsigned i=0;i<8;i++) {
        float a=(i&1)?1:-1,b=(i&2)?1:-1,c=(i&4)?1:-1;
        float z=a*si+c*co;
        v[i]=(vec3){a*co-c*si,b*.9f+z*.435f,3.8f+z*.9f-b*.435f};
    }
    unsigned char grid[1024];
    uint16_t palette[16]={0x0828,0x4eff,0x124b,0xff64,0xf94d};
    for (unsigned i=0;i<1024;i++) {
        unsigned x=i%32,y=i/32;
        grid[i]=(!x||!y||x==31||y==31)?3:((x^y)&4)?1:2;
    }
    texture(s,palette,grid);
    const unsigned faces[][5]={
        {0,2,3,1,0x17ff},{4,5,7,6,0xf9aa},{0,1,5,4,0xc0df},
        {2,6,7,3,0xff47},{0,4,6,2,0xfce4},{1,3,7,5,0x576c}
    };
    for (int i=0;i<6;i++) {
        const unsigned *f=faces[i];
        if (i<2) {
            mesh_vertex a={v[f[0]],0,0},b={v[f[1]],0,32};
            mesh_vertex c={v[f[2]],32,32},d={v[f[3]],32,0};
            mesh_face(s,a,b,c,112,0);
            mesh_face(s,a,c,d,112,0);
            continue;
        }
        lit_point corners[4];
        for (int j=0;j<4;j++) {
            vec3 q=v[f[j]];
            unsigned light=(unsigned)(24+q.y*5);
            unsigned haze=(unsigned)((q.z-2)*5);
            corners[j]=(lit_point){{160+168*q.x/q.z,112-168*q.y/q.z,65000/q.z},
                                  illuminate(f[4],light,0x600f,haze)};
        }
        lit_triangle(s,corners[0],corners[1],corners[2],0);
        lit_triangle(s,corners[0],corners[2],corners[3],0);
    }
    rect(s,54,164,258,199,0x237f,60000,GPU_BLEND|GPU_NO_WRITE);
    rect(s,165,146,295,181,0xe833,61000,GPU_BLEND|GPU_NO_WRITE);
}

void bar(scene *s,packet *p,int l,int r,unsigned depth,unsigned color)
{
    if (l<0) l=0;
    if (r>320) r=320;
    if (l<r && !span(p,l,r,depth,color,0,0)) s->skipped++;
}

// Shared, opaque and legible against either game. Stays above the
// scene so scaled transfers can never duplicate part of this label.
void show_low_battery(scene *s,packet *p,int row)
{
    if (row<3 || row>=21) return;
    bar(s,p,5,85,65535,0xa005);
    caption(s,p,11,7,2,row,"LOW BAT",0xffed);
}

// Only enabled on demand. Leave the lap timer and beacon count intact.
void show_rate(scene *s,packet *p,int x,int row,unsigned tenths,unsigned quality)
{
    if (row<7 || row>=17) return;
    if (tenths>999) tenths=999;
    char digits[]="00.0";
    digits[0]+=(tenths/100)%10;
    digits[1]+=(tenths/10)%10;
    digits[3]+=tenths%10;
    caption(s,p,x,7,2,row,digits,0xffff);
    caption(s,p,x+44,7,2,row,"FPS",tenths<200?0xfb25:0x5ff9);
    for (unsigned i=0;i<3;i++) {
        int l=x+77+(int)i*4;
        if (row>=13-(int)i*3) bar(s,p,l,l+3,65535,i<=quality?0xff67:0x422c);
    }
}

// 4x5 glyphs packed row-major. Draw each word as a mask over the scene.
unsigned glyph(char ch)
{
    static const unsigned alphabet[]={
        0x699f9,0xe9e9e,0x78887,0xe999e,0xf8e8f,0xf8e88,0x78b97,0x99f99,0xe444e,
        0x31196,0x9aca9,0x8888f,0x9ff99,0x9db99,0x69996,0xe9e88,0x699b7,0xe9ea9,
        0x7861e,0xf6666,0x99996,0x99966,0x99ff9,0x99699,0x99666,0xf124f
    };
    static const unsigned digits[]={0x69996,0x26227,0xe168f,0xe161e,0x99f11,
                                    0xf8e1e,0x68e96,0xf1244,0x69696,0x69716};
    if (ch>='A'&&ch<='Z') return alphabet[ch-'A'];
    if (ch>='0'&&ch<='9') return digits[ch-'0'];
    switch(ch) {
    case '/':return 0x11248;
    case ':':return 0x02020;
    case '.':return 2;
    case '-':return 0x00f00;
    case '+':return 0x04e40;
    default:return 0;
    }
}

void caption(scene *s,packet *p,int x,int y,int scale,int row,const char *label,unsigned color)
{
    if (row<y || row>=y+5*scale || scale<1) return;
    unsigned shift=4*(4-(row-y)/scale);
    while (*label) {
        unsigned mask=0,n=0;
        for (;n<3 && *label;n++) {
            unsigned bits=(glyph(*label++)>>shift)&15;
            for (unsigned k=0;k<4;k++)
                if (bits&(8u>>k)) mask|=1u<<(5*n+k);
        }
        int end=x+(5*n-1)*scale;
        if (mask && end>0 && x<320) {
            unsigned skip=x<0?-x:0;
            unsigned step=256/scale;
            if (!emit(p,0x2000,63,mask,0) || !emit(p,0x4000,skip*step+32,step,0) ||
                !span(p,x<0?0:x,end>320?320:end,65535,color,GPU_MASK,63)) s->skipped++;
        }
        x+=n*5*scale;
    }
}
