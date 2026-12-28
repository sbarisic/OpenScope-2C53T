// Emulate the FPGA packet return and deferred panel DMA for both
// the direct presentation tests and the USB session integration test.
#pragma once
#include "graphics.h"
static struct {struct graphics gfx;} storage;
static struct {unsigned CYCCNT,clr,scr;} regs;
#define DWT (&regs)
#define GPIOB (&regs)
#define CS 64
#define PANEL 1
#define LCD_DATA_ADDR ((volatile uint16_t*)0x60020000)
static bool pending_line,overlap;
static unsigned cast_cycles;
static uint16_t pixels[240*320],line[320],atlas[TEX_WORDS];
static unsigned written,tag,old_tag,check,remaining;
static uint16_t *draining;
static unsigned count;
static unsigned inject,inject_row=7;
static bool fail(unsigned code) {run.error=code;return false;}
static void watchdog_feed(void) {}
secondary *world(void) {return &storage.gfx.voxel;}
static void lcd_set_window(unsigned x,unsigned y,unsigned w,unsigned h)
{
    assert(!x && !y && w==320 && h==240);
    written=0;
}
#ifndef GPU_RALLY
static void profile_column(void) {voxel_column(world());}
#endif
static void panel_start_dma(unsigned ch,uint16_t *src,unsigned n)
{
    assert(ch==1 && !draining && (n==320 || n==640));
    draining=src;
    count=n;
}
static bool panel_finish(unsigned ch)
{
    assert(ch==1 && draining && written+count<=76800);
    memcpy(pixels+written,draining,count*2);
    written+=count;
    draining=NULL;
    return true;
}
#ifdef GPU_INDEX_TEST
#include "index_panel.inc"
// Test buffer lifetimes independently of the RTL. Find any valid token
// for the reference pixel. Verilator separately checks the actual tokens.
static unsigned opcode;
static bool store_ids,have_ids;
static index_palette last_palette;
static bool present_ids[256];
static void return_ids(volatile uint16_t *dst)
{
    assert(have_ids && dst!=LCD_DATA_ADDR);
    unsigned last=0;
    for (unsigned x=0;x<320;x++) {
        if (!present_ids[last] || last_palette.rgb[last]!=line[x]) {
            last=0;
            while (last<256 && (!present_ids[last] || last_palette.rgb[last]!=line[x])) last++;
        }
        assert(last<256);
        if (!(x&1)) dst[x/2]=last<<8;
        else dst[x/2]|=last;
    }
}
#endif
static void prepare_next(void);
static bool spi_words(uint16_t *src,volatile uint16_t *dst,unsigned n,bool work)
{
    assert(!work && dst!=draining);
    if (n==4) {
#ifdef GPU_INDEX_TEST
        assert(!remaining && src[0]>=0x4704 && src[0]<=0x4706);
        opcode=src[0];
        store_ids=src[2]==0x8000;
#else
        assert(!remaining && src[0]==0x4704);
#endif
        tag=src[1];
        check=src[3];
        dst[1]=0x4751;
        dst[2]=0x800|old_tag;
        dst[3]=0x9800|tag;
        if (inject && (tag&255)==inject_row) dst[2]^=inject;
        remaining=320;
        return true;
    }
#ifdef GPU_INDEX_TEST
    assert(n==(opcode==0x4705?160u:320u) && remaining==320);
    assert(index_submit());
    const packet *input=(const packet *)src;
    if (n==160) {
        assert(index_fits(input) && index_crc(input->check)==check);
        check=input->check;
    }
#else
    assert(n==320 && remaining==320);
#endif
    remaining=0;
    if (overlap && pending_line) prepare_next();
#ifdef GPU_INDEX_TEST
    if (opcode!=0x4704) return_ids(dst);
    else
#endif
    if (dst==LCD_DATA_ADDR) {
        assert(written+320<=76800);
        memcpy(pixels+written,line,640);
        written+=320;
    } else memcpy((void*)dst,line,640);
    packet p={.check=check};
    memcpy(p.data,src,640);
#ifdef GPU_INDEX_TEST
    have_ids=store_ids;
    if (store_ids) {
        assert(index_build(input,&last_palette));
        memset(present_ids,0,sizeof present_ids);
        for (unsigned i=0;i<input->used;i+=4) if ((src[i]&0xfc00)==0x7000) {
            memcpy(last_palette.rgb+128,atlas+TEX_PALETTE,256);
            memset(present_ids+128,1,128);
        }
        for (unsigned i=0;i<input->used;i+=4) if ((src[i]&0x8000) && !(src[i]&GPU_INDEXED)) {
            present_ids[i/4]=true;
            present_ids[128+i/4]|=(src[i]&GPU_TEXTURE)!=0;
        }
    }
#endif
    assert(reference(&p,line,atlas));
    old_tag=tag;
#ifndef GPU_RALLY
    if (overlap && world()->next_column<VIEW_W && run.path==ISLAND_FAST)
        profile_column();
#endif
    return true;
}
#include "present.inc"
