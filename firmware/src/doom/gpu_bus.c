#ifdef DOOM_GPU
#include "gpu_bus.h"
#include "gpu_lz4.h"
#include "doom_image.h"
#include "store.h"
#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "task.h"
#include "watchdog.h"

enum { CLK=8, MISO=16, MOSI=32, CS=64, HEAD=14 };
#define RX DMA1_CHANNEL1
#define TX DMA1_CHANNEL2
static union {
    uint8_t block[1024];
    struct { uint8_t tx[512],rx[512]; } io;
} mem;
static unsigned size, seq, started;
unsigned gpu_mhz,gpu_bytes,gpu_wait,gpu_error;
uint32_t gpu_cycles(void) { return DWT->CYCCNT; }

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

static bool bitstream(bool transmit)
{
    unsigned p=0, sum=0;
    for (unsigned i=0;i<GPU_IMAGE_SIZE;i+=1024) {
        unsigned n=GPU_IMAGE_SIZE-i;
        if (n>1024) n=1024;
        if (sizeof gpu_image-p<2) return false;
        unsigned packed=gpu_image[p]+256u*gpu_image[p+1];
        p+=2;
        if (packed>sizeof gpu_image-p || !gpu_unpack(mem.block,n,gpu_image+p,packed))
            return false;
        sum=game_crc(sum,mem.block,n);
        if (transmit) for (unsigned j=0;j<n;j++) bb(mem.block[j]);
        p+=packed;
        watchdog_feed();
    }
    return p==sizeof gpu_image && sum==GPU_IMAGE_CRC;
}

/* Mode 3, 120 MHz APB1. SPI clocks are also the raster clock. Reset
 * the transaction parser during CS high before starting the next DMA.
 * DMA1 flexible requests follow can_listen.c, with no interrupts armed.
 * A single owner polls RX completion before handing buffers back. */
static void speed(unsigned br)
{
    SPI3->ctrl1=0x307u|(br<<3);
    SPI3->ctrl1|=64;
    gpu_mhz=60u>>br;
}
static void put32(uint8_t *p,uint32_t v)
{
    p[0]=v>>24; p[1]=v>>16; p[2]=v>>8; p[3]=v;
}
bool gpu_send(uint8_t op,unsigned slot,uint32_t pos,uint32_t step,const uint8_t *src,unsigned n)
{
    if (size || !n || n>494 || slot>0x7fff) return false;
    switch (op) {
    case TEXTURE: if (!src || slot+n>4096) return false; break;
    case LIGHT: if (!src || slot+n>2048) return false; break;
    case COLUMN: if (slot&127) return false; break;
    case SPAN: if (slot&4095) return false; break;
    case IDENT: if (slot) return false; break;
    default: return false;
    }
    uint8_t *p=mem.io.tx;
    p[0]=op; p[1]=++seq;
    p[2]=slot>>8; p[3]=slot;
    put32(p+4,pos); put32(p+8,step);
    p[12]=n>>8; p[13]=n;
    if (src) memcpy(p+HEAD,src,n);
    size=HEAD+n+4;
    gpu_bytes+=size;
    RX->maddr=(uintptr_t)mem.io.rx;
    TX->maddr=(uintptr_t)p;
    RX->dtcnt=TX->dtcnt=size;
    DMA1->clr=255;
    __DMB();
    GPIOB->clr=CS;
    started=gpu_cycles();
    RX->ctrl=(3u<<12)|(1u<<7)|1u;
    TX->ctrl=(2u<<12)|(1u<<7)|(1u<<4)|1u;
    SPI3->ctrl2=3;
    return true;
}

/* CRC-32/MPEG-2, MSB first. Include the tag and header even on reads.
 * A bad upload poisons the cache, so the renderer permanently retires
 * the device on any failure. */
static uint32_t wire_crc(uint32_t s,const uint8_t *p,unsigned n)
{
    static const uint32_t table[16]={
        0,0x04c11db7,0x09823b6e,0x0d4326d9,0x130476dc,0x17c56b6b,0x1a864db2,0x1e475005,
        0x2608edb8,0x22c9f00f,0x2f8ad6d6,0x2b4bcb61,0x350c9b64,0x31cd86d3,0x3c8ea00a,0x384fbdbd};
    while (n--) {
        s^=(uint32_t)*p++<<24;
        s=(s<<4)^table[s>>28];
        s=(s<<4)^table[s>>28];
    }
    return s;
}
const uint8_t *gpu_receive(void)
{
    if (!size) return NULL;
    unsigned start=gpu_cycles(), guard=100000;
    while (!(DMA1->sts&0x8a) && --guard && gpu_cycles()-started<480000) {}
    unsigned status=DMA1->sts;
    SPI3->ctrl2=0;
    RX->ctrl=TX->ctrl=0;
    unsigned busy=2048;
    while ((SPI3->sts&SPI_I2S_BF_FLAG) && --busy) {}
    GPIOB->scr=CS;
    DMA1->clr=255;
    __DMB();
    gpu_wait+=gpu_cycles()-start;
    unsigned n=size-HEAD-4;
    size=0;
    if (!busy || !guard || (status&0x8a)!=2 || RX->dtcnt || TX->dtcnt) {
        gpu_error=6;
        return NULL;
    }
    uint8_t *p=mem.io.tx,*q=mem.io.rx;
    bool write=p[0]==TEXTURE || p[0]==LIGHT;
    unsigned crc=wire_crc(wire_crc(~0u,p,HEAD),(write?p:q)+HEAD,n);
    put32(p+HEAD+n,crc);
    if (memcmp(q+HEAD+n,p+HEAD+n,4)) {
        gpu_error=7;
        return NULL;
    }
    return q+HEAD;
}

static bool probe(void)
{
    uint8_t data[256];
    const uint8_t *r;
    if (!gpu_send(IDENT,0,0,0,NULL,9) || !(r=gpu_receive())) return false;
    for (unsigned i=0;i<9;i++) if (r[i]!=0xa7) return false;
    for (unsigned i=0;i<256;i++) data[i]=(i*103+57)&255;
    if (!gpu_send(LIGHT,0,0,0,data,256) || !gpu_receive()) return false;
    for (unsigned i=0;i<4096;i+=256)
        if (!gpu_send(TEXTURE,i,0,0,data,256) || !gpu_receive()) return false;
    for (unsigned k=0;k<2;k++) {
        uint32_t pos=0x789abcde,step=0x1234fedc;
        if (!gpu_send(k?SPAN:COLUMN,0,pos,step,NULL,320) || !(r=gpu_receive())) return false;
        for (unsigned i=0;i<320;i++,pos+=step) {
            unsigned j=k?(((pos>>4)&4032)|(pos>>26)):(pos>>25);
            if (r[i]!=data[data[j&255]]) return false;
        }
    }
    return true;
}
unsigned gpu_bus_init(void)
{
    if (!bitstream(false)) return 1;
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
    bool ok=bitstream(true);
    GPIOB->scr=CS;
    command(0x41,4); command(0x11,8); command(0x3a,0);
    if (!ok) return 3;
    watchdog_feed();
    vTaskDelay(100);
    SPI3->ctrl2=0;
    speed(3);
    GPIOB->cfglr=(GPIOB->cfglr&~0x0ffff000u)|0x01989000u;
    DMA1->src_sel0_bit.ch1_src=DMA_FLEXIBLE_SPI3_RX;
    DMA1->src_sel0_bit.ch2_src=DMA_FLEXIBLE_SPI3_TX;
    DMA1->src_sel1_bit.dma_flex_en=1;
    RX->paddr=TX->paddr=(uintptr_t)&SPI3->dt;
    for (int br=3;br>=0;br--) {
        speed(br);
        if (!probe()) {
            if (br==3 || gpu_error==6) return gpu_error?gpu_error:4;
            speed(br+1);
            gpu_error=0;
            if (!probe()) return gpu_error?gpu_error:5;
            break;
        }
    }
    return 0;
}
#endif
