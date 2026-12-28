#include "bench.h"
#include "raster.h"
#include <string.h>
#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "task.h"
#include "lcd.h"
#include "watchdog.h"
#include "usb_debug.h"

enum { CLK=8, MISO=16, MOSI=32, CS=64 };
#define RX DMA1_CHANNEL1
#define TX DMA1_CHANNEL2
/* Board-proven SSPI sequence from fpga.c FPGA_CONFIG_B. Keep the SPI
 * peripheral out of the config transfer. Mode 3 data settles before
 * the rising edge. No writes to FPGA NVM or the instrument DACs. */
static uint8_t bb(uint8_t x)
{
    uint8_t r=0;
    for (unsigned i=0;i<8;i++) {
        GPIOB->clr=CLK;
        if (x&128) GPIOB->scr=MOSI;
        else GPIOB->clr=MOSI;
        GPIOB->scr=CLK;
        r=(r<<1)|!!(GPIOB->idt&MISO);
        x<<=1;
    }
    return r;
}
static void command(uint8_t op,unsigned read)
{
    bb(0);
    GPIOB->clr=CS;
    bb(op);
    bb(0);
    if (read) for (unsigned i=0;i<read+2;i++) bb(0);
    GPIOB->scr=CS;
}


#include "bitstream.inc"
#include "graphics.h"
union transfer_memory {
    struct graphics gfx;
    uint32_t scratch[16896];
    uint16_t pixels[38400];
#ifndef GPU_MANAGED
    uint8_t update[UPDATE_LIMIT];
#endif
} storage;
#ifndef GPU_MANAGED
uint8_t *update_buffer(void) { return storage.update; }
#endif

static void speed(unsigned br)
{
    SPI3->ctrl1=0x307u|(br<<3)|(1u<<11);
    SPI3->ctrl1|=64;
}
unsigned configure(void)
{
    const uint8_t *image=prepare_image(storage.scratch);
    if (!image) return 1;
    crm_periph_clock_enable(CRM_DMA1_PERIPH_CLOCK,TRUE);
    if ((RX->ctrl|TX->ctrl|DMA1_CHANNEL3->ctrl|DMA1_CHANNEL4->ctrl|
         DMA1_CHANNEL5->ctrl|DMA1_CHANNEL6->ctrl|DMA1_CHANNEL7->ctrl)&1) return 2;
    crm_periph_clock_enable(CRM_SPI3_PERIPH_CLOCK,TRUE);
    IOMUX->remap=(IOMUX->remap&~(7u<<24))|(2u<<24);
    gpio_pin_remap_config(SWJTAG_GMUX_010,TRUE);
    gpio_pin_remap_config(SPI3_GMUX_0010,TRUE);
    // Warm-handoff pin levels from guest-stream. Change only PB3..6,
    // PB11 and PC6, preserving the LCD, power latch and SPI2 flash CS.
    GPIOB->scr=CLK|CS|MISO|(1u<<11);
    GPIOB->clr=MOSI;
    GPIOB->cfglr=(GPIOB->cfglr&~0x0ffff000u)|0x01141000u;
    GPIOC->scr=CS;
    GPIOC->cfglr=(GPIOC->cfglr&~0x0f000000u)|0x01000000u;
    vTaskDelay(100);
    GPIOB->cfghr=(GPIOB->cfghr&~0xf000u)|0x1000;
    command(0x11,4); command(0x13,4); command(0x41,4);
    command(0x12,0); command(0x15,0);
    bb(0); GPIOB->clr=CS; bb(0x3b);
    bool ok=bitstream(image,true);
    GPIOB->scr=CS;
    command(0x41,4); command(0x11,8); command(0x3a,0);
    if (!ok) return 3;
    watchdog_feed();
    vTaskDelay(100);
    SPI3->ctrl2=0;
    speed(4);
    GPIOB->cfglr=(GPIOB->cfglr&~0x0ffff000u)|0x01989000u;
    crm_periph_clock_enable(CRM_DMA2_PERIPH_CLOCK,TRUE);
    return 0;
}

#define PANEL DMA2_CHANNEL1
#define HALF ((1u<<10)|(1u<<8))
_Static_assert(sizeof(struct graphics)<=UPDATE_LIMIT,"scene RAM budget");
secondary *world(void) {return &storage.gfx.voxel;}
static uint32_t saved[2];
static uint16_t dummy;
static uint32_t panel_start;

struct result run;
const char *const paths[PATHS]={"cpu","dma1","dma2","ram","direct","lines","baseline","compare","cube","serial","racecheck","race","islandcheck","island","islandfast","race192","race120"};

static bool fail(unsigned code)
{
    run.error=code;
    return false;
}

#ifdef GPU_INDEX_TEST
static void index_clear(void);
#endif
bool begin_bus(void)
{
    if ((RX->ctrl|TX->ctrl|PANEL->ctrl)&1) return fail(10);
#ifdef GPU_INDEX_TEST
    index_clear();
    index_short=index_packed=index_cycles=0;
#endif
    saved[0]=DMA1->src_sel0;
    saved[1]=DMA1->src_sel1;
    if (run.path>=RAM_CHECK && run.path!=BASELINE) {
        speed(run.br);
        DMA1->src_sel0_bit.ch1_src=DMA_FLEXIBLE_SPI3_RX;
        DMA1->src_sel0_bit.ch2_src=DMA_FLEXIBLE_SPI3_TX;
        DMA1->src_sel1_bit.dma_flex_en=1;
        RX->paddr=TX->paddr=(uintptr_t)&SPI3->dt;
    }
    return true;
}

void release_bus(void)
{
    SPI3->ctrl2=0;
    TX->ctrl=RX->ctrl=PANEL->ctrl=0;
    GPIOB->scr=CS;
    if (run.error) {
        crm_periph_reset(CRM_SPI3_PERIPH_RESET,TRUE);
        crm_periph_reset(CRM_SPI3_PERIPH_RESET,FALSE);
    }
    speed(4);
    DMA1->clr=255;
    DMA2->clr=15;
    DMA1->src_sel0=saved[0];
    DMA1->src_sel1=saved[1];
    __DSB();
}

static uint16_t pixel(unsigned x,unsigned y)
{
    unsigned d=(x-run.frames)&255;
    switch(run.pattern) {
    case 0:return 0xf800;
    case 1:return 0x07e0;
    case 2:return 0x001f;
    case 3:return ((x&32)?0xf800:0)|((x&64)?0x07e0:0)|((x&128)?31:0);
    case 4:return ((x^y)&8)?65535:0;
    case 5:return (x/16)*2048+(y/4)*32+(((x^y)/8)&31);
    case 6:return (!x||!y||x==319||y==239)?65535:((x*128+y%128)^((y/128)*32768));
    default:return (d==y||d==y+1)?65535:(d/8)*2048+(y/4)*32+((d^y)/8);
    }
}

// One independently checkable group of projected and lit vertices. The same
// worker runs on the MCU both alone and while DMA owns the bus.
static volatile float matrix[12]={.9f,.2f,.3f,1,-.2f,.91f,.1f,2,.19f,-.2f,.88f,6};
static void geometry(void)
{
    unsigned sum=0;
    for (int i=0;i<8;i++) {
        float x=(i&1)?3:-3,y=(i&2)?4:-4,z=(i&4)?6:-6;
        float w=matrix[8]*x+matrix[9]*y+matrix[10]*z+matrix[11];
        if (w<1) continue;
        float k=100/w;
        float u=160+k*(matrix[0]*x+matrix[1]*y+matrix[2]*z+matrix[3]);
        float v=120+k*(matrix[4]*x+matrix[5]*y+matrix[6]*z+matrix[7]);
        if (u>=0 && u<320 && v>=0 && v<240) {
            float light=x*.5f-y*.3f+z*.7f;
            unsigned shade=light>0?(unsigned)(light*32):0;
            sum=sum*33u+((unsigned)u<<16)+((unsigned)v<<8)+shade;
        }
    }
    run.checksum+=sum;
    run.work++;
}

static void panel_start_dma(dma_channel_type *ch,uint16_t *src,unsigned n)
{
    ch->ctrl=0;
    if (ch==RX) DMA1->clr=15;
    else DMA2->clr=15;
    ch->paddr=(uintptr_t)LCD_DATA_ADDR;
    ch->maddr=(uintptr_t)src;
    ch->dtcnt=n;
    panel_start=DWT->CYCCNT;
    __DSB();
    ch->ctrl=(1u<<14)|HALF|128|16|1;
}

static bool panel_finish(dma_channel_type *ch)
{
    // DTCNT can hit zero before the XMC store retires.
    volatile uint32_t *sts=ch==RX?&DMA1->sts:&DMA2->sts;
    uint32_t flags=*sts;
    if (!(flags&10)) run.stalls++;
    while (!(flags&10)) {
        if (DWT->CYCCNT-panel_start>US*10000) return fail(11);
        flags=*sts;
    }
    ch->ctrl=0;
    __DSB();
    if ((flags&10)!=2 || ch->dtcnt) {
        run.mismatch=((flags&15)<<16)|ch->dtcnt;
        return fail(12);
    }
    return true;
}

#ifdef GPU_INDEX_TEST
#include "index_panel.inc"
static void index_clear(void) { queued.copies=0;queued.draining=false; }
#endif
static unsigned cast_cycles;
#ifndef GPU_RALLY
static void profile_column(void)
{
    unsigned tick=DWT->CYCCNT;
    voxel_column(world());
    cast_cycles+=DWT->CYCCNT-tick;
}

#endif
static void prepare_next(void);
static bool pending_line;
static bool spi_words(uint16_t *src,volatile uint16_t *dst,unsigned n,bool work)
{
    uint32_t start=DWT->CYCCNT;
    DMA1->clr=255;
    RX->maddr=(uintptr_t)dst;
    TX->maddr=(uintptr_t)src;
    RX->dtcnt=TX->dtcnt=n;
    __DSB();
    RX->ctrl=(3u<<12)|HALF|(dst==LCD_DATA_ADDR?0:128)|1;
    TX->ctrl=(2u<<12)|HALF|(src==&dummy?0:128)|16|1;
    SPI3->ctrl2=3;
    run.setup+=DWT->CYCCNT-start;
#ifdef GPU_INDEX_TEST
    if (n>=160 && queued.copies && !index_submit()) return false;
#endif
    unsigned budget=(n*(80u<<run.br))+3000*US;
    while ((DMA1->sts&0x22)!=0x22 || RX->dtcnt || TX->dtcnt || (SPI3->sts&128)) {
        if (DMA1->sts&0x88) { run.mismatch=DMA1->sts; return fail(13); }
        if (SPI3->sts&64) return fail(14);
        if (DWT->CYCCNT-start>budget) return fail(15);
        if (work) geometry();
        if (pending_line) prepare_next();
#ifndef GPU_RALLY
#ifdef GPU_INDEX_TEST
        else if (n==160 && (run.path==ISLAND || run.path==ISLAND_FAST) &&
                 world()->next_column<VIEW_W && DWT->CYCCNT-start+1024 < n*(64u<<run.br))
            // Let a column outlast a short transfer instead of leaving all
            // terrain work until the end of the frame.
            profile_column();
#endif
        else if ((run.path==ISLAND || run.path==ISLAND_FAST) && n==320 && world()->next_column<VIEW_W &&
                 DWT->CYCCNT-start+12500 < n*(64u<<run.br))
            profile_column();
#endif
    }
    SPI3->ctrl2=0;
    TX->ctrl=RX->ctrl=0;
    __DSB();
    return ((DMA1->sts&0xaa)==0x22 && !(SPI3->sts&65)) || fail(16);
}

static bool header(unsigned y)
{
    uint16_t cmd[]={0x4701,(run.pattern<<8)|y,run.frames&255,0}, reply[4];
    GPIOB->clr=CS;
    if (!spi_words(cmd,reply,4,false)) return false;
    return (reply[1]==0x4751 && reply[2]==1 && reply[3]==cmd[1]) || fail(17);
}

#ifdef GPU_MANAGED
// Version query uses the normal SPI3 DMA path before ARC3 publication.
bool gpu_v2_probe(void)
{
    uint16_t cmd[4]={0x4707,0,0,0},reply[4];
    GPIOB->clr=CS;
    bool ok=spi_words(cmd,reply,4,false);
    GPIOB->scr=CS;
    return ok && reply[1]==0x4751 && reply[2]==0x0214;
}
#endif
#include "present.inc"

bool draw(unsigned count)
{
    if (run.path>=CUBE_CHECK) return present();
    uint16_t *buf=storage.pixels;
    if (run.path==BASELINE) {
        unsigned t=DWT->CYCCNT;
        do geometry(); while (DWT->CYCCNT-t<US*20000);
        return true;
    }
    if (run.path!=RAM_CHECK) lcd_set_window(0,0,320,240);
    if (run.path==BUFFERED) {
        if (!header(0)) return false;
        for (unsigned y=0;y<240;y++) {
            uint16_t *line=buf+(y%2)*320;
            if (!spi_words(&dummy,line,320,true)) return false;
            if (y && !panel_finish(PANEL)) return false;
            panel_start_dma(PANEL,line,320);
        }
        GPIOB->scr=CS;
        return panel_finish(PANEL);
    }
    for (unsigned off=0;off<count;off+=38400) {
        unsigned n=count-off;
        if (n>38400) n=38400;
        if (run.path<=DMA2_LCD) {
            for (unsigned i=0;i<n;i++) buf[i]=pixel(i%320,(off+i)/320);
            if (run.path==CPU) {
                for (unsigned i=0;i<n;i++) *LCD_DATA_ADDR=buf[i];
            } else {
                dma_channel_type *ch=run.path==DMA1_LCD?RX:PANEL;
                panel_start_dma(ch,buf,n);
                if (!panel_finish(ch)) return false;
            }
        } else {
            if (!header(off/320)) return false;
            if (!spi_words(&dummy,run.path==DIRECT?LCD_DATA_ADDR:buf,n,true)) return false;
            GPIOB->scr=CS;
            if (run.path==RAM_CHECK) {
                for (unsigned i=0;i<n;i++) {
                    if (buf[i]!=pixel(i%320,(off+i)/320)) {
                        run.mismatch=off+i;
                        return fail(18);
                    }
                }
            }
        }
        watchdog_feed();
    }
    return true;
}
