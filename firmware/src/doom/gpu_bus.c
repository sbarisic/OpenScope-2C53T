#ifdef DOOM_GPU
#include "gpu_bus.h"
#include "gpu_lz4.h"
#include "doom_image.h"
#include "store.h"
#include "at32f403a_407.h"
#ifdef DOOM_LINK
#include "at32f403a_407_crc.h"
#endif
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

#ifdef DOOM_LINK
static bool slow;
#endif
static bool bitstream(bool transmit)
{
    const uint8_t *image=gpu_image;
    unsigned length=sizeof gpu_image, sum_expected=GPU_IMAGE_CRC;
#ifdef DOOM_LINK
    if(slow) { image=gpu_slow; length=sizeof gpu_slow; sum_expected=GPU_SLOW_CRC; }
#endif
    unsigned p=0, sum=0;
    for (unsigned i=0;i<GPU_IMAGE_SIZE;i+=1024) {
        unsigned n=GPU_IMAGE_SIZE-i;
        if (n>1024) n=1024;
        if (length-p<2) return false;
        unsigned packed=image[p]+256u*image[p+1];
        p+=2;
        if (packed>length-p || !gpu_unpack(mem.block,n,image+p,packed))
            return false;
        sum=game_crc(sum,mem.block,n);
        if (transmit) for (unsigned j=0;j<n;j++) bb(mem.block[j]);
        p+=packed;
        watchdog_feed();
    }
    return p==length && sum==sum_expected;
}

/* Mode 3, 120 MHz APB1. The original rasterizer also clocks from SPI. Reset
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
/* CRC-32/MPEG-2, MSB first. Include the tag and header even on reads.
 * A bad upload poisons the cache, so the renderer permanently retires
 * the device on any failure. */
static uint32_t wire_crc(uint32_t s,const uint8_t *p,unsigned n)
{
    // Expand the eight basis vectors at compile time. One lookup per byte.
#define C2(x) (x), ((x)^0x04c11db7u)
#define C4(x) C2(x), C2((x)^0x09823b6eu)
#define C8(x) C4(x), C4((x)^0x130476dcu)
#define C16(x) C8(x), C8((x)^0x2608edb8u)
#define C32(x) C16(x), C16((x)^0x4c11db70u)
#define C64(x) C32(x), C32((x)^0x9823b6e0u)
#define C128(x) C64(x), C64((x)^0x34867077u)
    static const uint32_t table[256] __attribute__((section(".text.fast.linkcrc")))={C128(0),C128(0x690ce0eeu)};
#undef C128
#undef C64
#undef C32
#undef C16
#undef C8
#undef C4
#undef C2
    while (n--) s=(s<<8)^table[(s>>24)^*p++];
    return s;
}
#ifdef DOOM_LINK
unsigned gpu_hwcrc;

// The standalone guest has exclusive ownership of the CRC peripheral.
// The SPI wire order is big endian, including the unaligned reply at
// RX+1. Process complete words only and finish any tail in software.
static uint32_t packet_crc(const uint8_t *p,unsigned n)
{
    uint32_t s=~0u;
    if (gpu_hwcrc && n>=4) {
        CRC->ctrl=1;
        do {
            uint32_t word;
            memcpy(&word,p,sizeof word);
            CRC->dt=__REV(word);
            p+=4;
            n-=4;
        } while (n>=4);
        s=CRC->dt;
    }
    return wire_crc(s,p,n);
}

static __attribute__((noinline,noclone)) void crc_probe(void)
{
    crm_periph_clock_enable(CRM_CRC_PERIPH_CLOCK,TRUE);
    CRC->ctrl=0;
    CRC->poly=0x04c11db7u;
    CRC->idt=~0u;
    gpu_hwcrc=1;
    for(unsigned i=0;i<32;i++) mem.io.tx[i]=(uint8_t)(i*151+71);
    for(unsigned i=0;i<8;i++) {
        uint8_t *p=mem.io.tx+(i>>2);
        unsigned n=24+(i&3);
        if(packet_crc(p,n)!=wire_crc(~0u,p,n)) {
            gpu_hwcrc=0;
            break;
        }
    }
}

static __attribute__((noinline)) bool link_dma(unsigned length)
{
    uint8_t *p=mem.io.tx;
    size=length;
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
    size=0;
    if (!busy || !guard || (status&0x8a)!=2 || RX->dtcnt || TX->dtcnt) {
        gpu_error=6;
        return false;
    }
    return true;
}
#include "packed_game.h"

// See doom_link.v. SCLK stops between transfers. A six-byte poll gives the
// toggle synchronizers enough clocks to advertise a stable count. Only the
// subsequent CRC-checked exchange can release a result to the framebuffer.
enum { LINK_HEAD=18, DRAIN=0xe0 };
static unsigned expected, consumed;
static bool credit;
static const uint8_t *returned;
unsigned gpu_rate,gpu_pairs,gpu_saved,gpu_polls,gpu_overlap,gpu_forwarded,gpu_fallback,gpu_measured,gpu_first_rate;
uint32_t gpu_fault_detail,gpu_first_fault;
static bool poll_ready(void)
{
    unsigned start=gpu_cycles(), guard=1024;
    do {
        mem.io.tx[0]=0;
        gpu_polls++;
        if(!link_dma(6)) return false;
        if(mem.io.rx[1]==0x5a && mem.io.rx[2]==(uint8_t)seq &&
           !(mem.io.rx[3]&0xbe)) return true;
    } while(--guard && gpu_cycles()-start<480000);
    gpu_error=11;
    memcpy(&gpu_fault_detail,mem.io.rx+1,4);
    return false;
}

static unsigned heartbeat(void)
{
    unsigned v=mem.io.rx[5];
    v^=v>>4; v^=v>>2; v^=v>>1;
    return v;
}

static bool measure(unsigned rate)
{
    // One Gray code step per 1024 renderer ticks. Use a short window
    // below one counter wrap, account for interrupts via the DWT delta.
    for(unsigned attempt=0;attempt<3;attempt++) {
        if(!poll_ready()) return false;
        unsigned v=heartbeat(), start=gpu_cycles();
        unsigned guard=480000;
        while(gpu_cycles()-start<360000 && --guard) {}
        if(!guard) break;
        if(!poll_ready()) return false;
        unsigned elapsed=gpu_cycles()-start;
        if(elapsed>480000) continue;
        unsigned edges=(heartbeat()-v)&255;
        gpu_measured=(edges*2457600u+elapsed/2)/elapsed;
        unsigned want=elapsed*rate/245760;
        if(edges+2>=want && edges<=want+2) return true;
    }
    gpu_error=12;
    return false;
}

// A successful request implicitly acknowledges the last result. A drain
// leaves it readable. The next request discards that already consumed copy.
static bool exchange(uint8_t op,unsigned slot,uint32_t pos,uint32_t step,
                     const uint8_t *src,unsigned n)
{
    // An upload ACK is already a fresh credit for the next command.
    // No transaction or independent producer can intervene.
    if(n>320 || slot>0x7fff || (!credit && !poll_ready())) return false;
    credit=false;
    uint8_t *tx=mem.io.tx,*rx=mem.io.rx;
    unsigned encoded=((rx[3]&1)<<8)|rx[4];
    unsigned flags=rx[3];
    if(!consumed && (encoded>expected || (expected && !encoded) ||
       ((flags&64)!=0)!=(encoded<expected))) return false;
    unsigned bytes=src?packed_forward(src,n,tx+LINK_HEAD):0;
    if(src && !bytes) {
        bytes=n;
        memcpy(tx+LINK_HEAD,src,n);
    }
    unsigned body=consumed?0:encoded;
    if(bytes>body) body=bytes;
    if(!body) body=1;
    unsigned end=LINK_HEAD+body;
    if(end+4>sizeof mem.io.tx) return false;
    memset(tx+LINK_HEAD+bytes,0,body-bytes);
    tx[0]=op; tx[1]=(uint8_t)(seq+1);
    tx[2]=slot>>8; tx[3]=slot;
    put32(tx+4,pos); put32(tx+8,step);
    tx[12]=n>>8; tx[13]=n; tx[14]=bytes>>8; tx[15]=bytes;
    tx[16]=end>>8; tx[17]=end;
    put32(tx+end,packet_crc(tx,end));
    if(!link_dma(end+4)) return false;
    if(rx[1]!=0x5a || rx[2]!=(uint8_t)seq || rx[3]!=flags ||
       rx[4]!=(uint8_t)encoded || packet_crc(rx+1,end+3)!=0) {
        gpu_error=7;
        return false;
    }
    if(!consumed && expected) {
        // A raw reply stays valid in RX until the next exchange. The
        // caller scatters it immediately, before reusing either buffer.
        returned=rx+LINK_HEAD;
        if(encoded!=expected) {
            if(!link_decode(returned,encoded,tx,expected)) return false;
            returned=tx;
        }
        gpu_overlap+=encoded<bytes?encoded:bytes;
        gpu_saved+=expected-encoded;
        if(op!=DRAIN) gpu_pairs++;
    }
    if(src) {
        gpu_saved+=n-bytes;
        if(bytes<n) gpu_forwarded++;
    }
    consumed=op==DRAIN;
    if(!consumed) seq++;
    expected=(op==COLUMN || op==SPAN)?n:0;
    return true;
}

bool gpu_send(uint8_t op,unsigned slot,uint32_t pos,uint32_t step,const uint8_t *src,unsigned n)
{
    if(!n || n>320) return false;
    switch(op) {
    case TEXTURE: if(!src || slot>4096-n) return false; break;
    case LIGHT: if(!src || slot>2048-n) return false; break;
    case COLUMN: if(src || (slot&127)) return false; break;
    case SPAN: if(src || (slot&4095)) return false; break;
    default: return false;
    }
    return exchange(op,slot,pos,step,src,n);
}

const uint8_t *gpu_receive(void)
{
    if(!expected) {
        credit=poll_ready();
        return credit?mem.io.tx:NULL;
    }
    return exchange(DRAIN,0,0,0,NULL,0)?returned:NULL;
}
const uint8_t *gpu_pair(uint8_t op,unsigned slot,uint32_t p,uint32_t step,
                        const uint8_t *src,unsigned n)
{
    if(!expected || !gpu_send(op,slot,p,step,src,n)) return NULL;
    return returned;
}

#else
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

#endif
static bool probe(void)
{
    uint8_t data[256];
    const uint8_t *r;
#ifndef DOOM_LINK
    if (!gpu_send(IDENT,0,0,0,NULL,9) || !(r=gpu_receive())) return false;
    for (unsigned i=0;i<9;i++) if (r[i]!=0xa7) return false;
#endif
    for (unsigned i=0;i<256;i++) data[i]=(i*103+57)&255;
    if (!gpu_send(LIGHT,0,0,0,data,256) || !gpu_receive()) return false;
    for (unsigned i=0;i<4096;i+=256)
        if (!gpu_send(TEXTURE,i,0,0,data,256) || !gpu_receive()) return false;
    for (unsigned k=0;k<2;k++) {
        uint32_t pos=0x789abcde,step=0x1234fedc;
        if (!gpu_send(k?SPAN:COLUMN,0,pos,step,NULL,320) || !(r=gpu_receive())) return false;
        for (unsigned i=0;i<320;i++,pos+=step) {
            unsigned j=k?(((pos>>4)&4032)|(pos>>26)):(pos>>25);
            if (r[i]!=data[data[j&255]]) {
#ifdef DOOM_LINK
                gpu_fault_detail=(k<<31)|(i<<16)|(r[i]<<8)|data[data[j&255]];
                gpu_error=13;
#endif
                return false;
            }
        }
    }
#ifdef DOOM_LINK
    // A solid column must compress. Receive it during an independent
    // upload, testing both RAM ports before enabling the scheduler.
    if(!gpu_send(COLUMN,0,0,0,NULL,168)) return false;
    r=gpu_pair(TEXTURE,128,0,0,data,128);
    if(!r) return false;
    for(unsigned i=0;i<168;i++) if(r[i]!=data[data[0]]) return false;
    if(!gpu_receive()) return false;
#endif
    return true;
}
static unsigned configure(void)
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
#ifdef DOOM_LINK
    seq=consumed=expected=gpu_error=0;
    credit=false;
    gpu_rate=slow?25:100;
    if(!measure(gpu_rate)) return gpu_error?gpu_error:12;
#endif
    for (int br=3;br>=0;br--) {
        speed(br);
        if (!probe()) {
#ifdef DOOM_LINK
            // A corrupted request may have advanced either endpoint.
            // Reconfigure before any further use of the mailbox.
            return gpu_error?gpu_error:4;
#endif
            if (br==3 || gpu_error==6) return gpu_error?gpu_error:4;
            speed(br+1);
            gpu_error=0;
            if (!probe()) return gpu_error?gpu_error:5;
            break;
        }
    }
    return 0;
}
#ifdef DOOM_LINK
// A live SSPI design can still return the previous transaction tag after
// another configuration sequence. Enter the fallback through the same
// MCU reset path as a normal cold probe. Never reset from a gameplay fault.
static volatile uint32_t retry[5] __attribute__((section(".noinit")));
enum { GPU_RETRY = 0x32475055 };
void gpu_request_slow(unsigned reason)
{
    retry[1]=~(uint32_t)GPU_RETRY;
    retry[2]=reason;
    retry[3]=gpu_measured;
    retry[4]=gpu_fault_detail;
    retry[0]=GPU_RETRY;
    __DSB();
}
#endif
unsigned gpu_bus_init(void)
{
#ifdef DOOM_LINK
    crc_probe();
    slow=retry[0]==GPU_RETRY && retry[1]==~(uint32_t)GPU_RETRY;
    retry[0]=retry[1]=0;
    if(slow) {
        gpu_fallback=retry[2];
        gpu_first_rate=retry[3];
        gpu_first_fault=retry[4];
        return configure(); // Exactly one attempt, then stay on the MCU.
    }
    gpu_fallback=configure();
    gpu_first_rate=gpu_measured;
    gpu_first_fault=gpu_fault_detail;
    if(!gpu_fallback || gpu_fallback==2 || gpu_fallback==6) return gpu_fallback;
    gpu_request_slow(gpu_fallback);
    NVIC_SystemReset();
    return gpu_fallback;
#else
    return configure();
#endif
}
#endif
