/* Compile with -DDOOM_GPU -Isrc/doom -I../fpga/out/doom and src/doom/gpu.c */
#include "gpu.h"
#include "gpu_bus.h"
#include "gpu_lz4.h"
#include "doom_image.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

unsigned wad_cycles;
void gpu_lcd_init(void) {}
unsigned gpu_mhz=60,gpu_bytes,gpu_wait,gpu_error;
static uint8_t tex[4096],light[2048],reply[512],image[GPU_IMAGE_SIZE];
static bool busy,drop,wrong;
unsigned gpu_bus_init(void) { return 0; }
uint32_t gpu_cycles(void) { static unsigned t; return ++t; }
bool gpu_send(uint8_t op,unsigned slot,uint32_t p,uint32_t step,const uint8_t *src,unsigned n)
{
    assert(!busy && n<=494);
    busy=true;
    if (op==TEXTURE) memcpy(tex+slot,src,n);
    else if (op==LIGHT) memcpy(light+slot,src,n);
    else for (unsigned i=0;i<n;i++,p+=step) {
        unsigned a=op==SPAN ? ((p>>10)&63)*64+(p>>26) : (slot&4095)+(p>>25);
        reply[i]=light[256*(slot>>12)+tex[a]];
    }
    return true;
}
const uint8_t *gpu_receive(void)
{
    assert(busy);
    busy=false;
    if (wrong) reply[0]^=1;
    return drop?NULL:reply;
}
int main(void)
{
    unsigned j=0,sum=~0u;
    for (unsigned i=0;i<sizeof image;i+=1024) {
        unsigned n=sizeof image-i;
        if (n>1024) n=1024;
        unsigned l=gpu_image[j]+256*gpu_image[j+1];
        j+=2;
        assert(j+l<=sizeof gpu_image && gpu_unpack(image+i,n,gpu_image+j,l));
        j+=l;
    }
    for (unsigned i=0;i<sizeof image;i++) {
        sum^=image[i];
        for (unsigned b=0;b<8;b++) sum=(sum>>1)^(0xedb88320u&-(sum&1u));
    }
    assert(j==sizeof gpu_image && ~sum==GPU_IMAGE_CRC);
    assert(!gpu_unpack(image,8,(uint8_t[]){0,0,0},3));
    assert(!gpu_unpack(image,8,(uint8_t[]){255,255},2));
    assert(!gpu_unpack(image,8,(uint8_t[]){16,0,3,0},4));
    gpu_boot(); gpu_mode(2);
    static uint8_t dst[320*168],src[4096],map[256];
    for (int k=0;k<3;k++) {
        for (unsigned trial=0;trial<40;trial++) {
            for (unsigned i=0;i<4096;i++) src[i]=rand();
            for (unsigned i=0;i<256;i++) map[i]=rand();
            uint32_t p=rand(),s=rand();
            gpu_plane();
            assert(gpu_draw(k,dst,src,map,168,p,s,128));
            gpu_sync();
            for (unsigned i=0;i<168;i++,p+=s) {
                unsigned v=k==GPU_FLAT?((p>>4)&4032)|(p>>26):p>>25;
                assert(dst[i*(k==GPU_FLAT?1:320)]==map[src[v]]);
            }
        }
    }
    assert(!gpu_draw(GPU_POST,dst,src,map,3,0,1u<<25,2));
    // A one-byte post must never validate an older, longer slot tail.
    memset(src,71,128);
    for(unsigned i=0;i<256;i++) map[i]=i;
    assert(gpu_draw(GPU_POST,dst,src,map,1,0,1u<<25,1));
    gpu_sync();
    memset(src+1,0,127);
    assert(gpu_draw(GPU_POST,dst,src,map,128,0,1u<<25,128));
    gpu_sync();
    assert(dst[0]==71 && dst[320]==0 && dst[127*320]==0 && !gpu_error);
    gpu_mode(1);
    gpu_begin();
    assert(gpu_draw(GPU_WALL,dst,src,map,128,0,1u<<25,128));
    gpu_sync();
    for (unsigned i=0;i<128;i++) assert(dst[i*320]==map[src[i]]);
    assert(!gpu_draw(GPU_POST,dst,src,map,5,0,1u<<25,5));
    gpu_mode(0);
    assert(!gpu_draw(GPU_WALL,dst,src,map,128,0,1u<<25,128));
    for (int i=0;i<2;i++) {
        gpu_boot(); gpu_mode(2);
        assert(gpu_draw(GPU_POST,dst,src,map,2,0,1u<<25,2));
        unsigned a=map[src[0]],b=map[src[1]];
        memset(src,0,128); memset(map,0,256);
        wrong=i; drop=!i;
        gpu_sync();
        assert(dst[0]==a && dst[320]==b && !busy);
        assert(!gpu_draw(GPU_POST,dst,src,map,2,0,1u<<25,2));
        drop=wrong=false;
    }
    puts("PASS compressed image, bounds, 120 draws, stale inputs, timeout and wrong pixels");
}
