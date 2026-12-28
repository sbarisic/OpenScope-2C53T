#pragma once
#include <stdbool.h>
#include <stdint.h>

// Managed rally draws roads and props directly as spans. Right-size its
// geometry pool to the voxel history footprint, leaving room for the car.
#if defined(GPU_MANAGED) || defined(GPU_RALLY)
enum { MAX_TRIS=690 };
#else
enum { MAX_TRIS=1100 };
#endif
enum { WIDTH=320, HEIGHT=240, MAX_ACTIVE=192,
       TEX_PALETTE=1088, TEX_WORDS=1216, GPU_UPLOADS=18, GPU_DECAL=64, GPU_SHADED=1, GPU_INDEXED=0x0400, GPU_DEPTH_SLOPE=0x0200,
       GPU_BLEND=0x4000, GPU_NO_WRITE=0x2000, GPU_TEXTURE=0x1000, GPU_MASK=0x0800 };
typedef struct { float x,y,z; } vec3;
typedef struct { float x,y,iz; } screen;
typedef struct {
    uint16_t data[320],used,ready,check;
} packet;
typedef struct {
    screen v[3];
    uint16_t rgb,style,next;
    uint16_t bottom;
    int16_t uv[3][2];
} primitive;
typedef struct scene scene;
struct scene {
    void (*composite)(const scene *,uint16_t *,unsigned);
    void (*layer)(scene *,packet *,int,int);
    void *user;
    union {
        primitive tris[MAX_TRIS];
        uint16_t previous[120][160]; // no triangle submissions during voxel display
    };
    uint16_t first[HEIGHT],active[MAX_ACTIVE],num,live,next_bucket;
    unsigned skipped,peak,commands;
    int left,top,right,bottom;
    uint16_t sky[HEIGHT],atlas[TEX_WORDS];
    bool indexed,cheap;
    unsigned retries,active_peak;
    const uint16_t *verge; // optional replacement for page 3
    const uint16_t *materials; // immutable packed 4 pages then 8 ramps
    unsigned layer_clears_from; // opaque depth-zero coverage on every following row
};
void bar(scene *s,packet *p,int l,int r,unsigned depth,unsigned color);
void show_low_battery(scene *s,packet *p,int row);
void show_rate(scene *s,packet *p,int x,int row,unsigned tenths,unsigned quality);
unsigned glyph(char ch);
void caption(scene *s,packet *p,int x,int y,int scale,int row,const char *label,unsigned color);
void scene_begin(scene *s,uint16_t clear);
void viewport(scene *s,int l,int t,int r,int b);
void triangle(scene *s,screen a,screen b,screen c,uint16_t color,unsigned style);
void face(scene *s,vec3 a,vec3 b,vec3 c,float horizon,uint16_t color,unsigned style);
void rect(scene *s,int l,int t,int r,int b,uint16_t color,float depth,unsigned style);
typedef struct { screen p; uint16_t rgb; } lit_point;
void lit_triangle(scene *s,lit_point a,lit_point b,lit_point c,unsigned style);
uint16_t illuminate(uint16_t rgb,unsigned light,uint16_t fog,unsigned haze);
typedef struct { vec3 p; float u,v; } mesh_vertex;
void mesh_face(scene *s,mesh_vertex a,mesh_vertex b,mesh_vertex c,float horizon,unsigned style);
bool texture(scene *s,const uint16_t *palette,const uint8_t *pixels);
void backdrop(scene *s);
void demo(scene *s,unsigned tick);
static inline unsigned upload_count(const scene *s) {
    return s->materials?GPU_UPLOADS:s->indexed?4:0;
}
void compact_bar(scene *s,packet *p,int l,int r,unsigned depth,unsigned page,
                 int u,int du,int v,int light,int step,unsigned cutout,unsigned coverage);
void material_bar(scene *s,packet *p,int l,int r,unsigned depth,unsigned page,
                  int u,int du,int v,int light,int step);
void texture_packet(const scene *s,packet *p,unsigned chunk);
void encode_line(scene *s,packet *out,unsigned row);
bool reference(const packet *p,uint16_t *dst,uint16_t *tex);
uint16_t tint(uint16_t rgb,uint16_t fog,unsigned light);
