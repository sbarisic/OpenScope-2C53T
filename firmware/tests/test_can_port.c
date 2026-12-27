/* Exercise the real acquisition state machine against register stand-ins.
 * DMA request wiring, interrupt latency and analog levels need hardware. */
#include <assert.h>
#include <stdio.h>
#include "can_listen.h"
#include "shared_mem.h"
#define CAN_PORT_TEST
typedef unsigned TickType_t, TaskHandle_t, BaseType_t, persist_mode_t;
static struct { uint32_t ctrl,dtcnt; uintptr_t maddr,paddr; } channels[7];
static struct {
    union { unsigned src_sel0; struct { unsigned ch1_src:8,ch2_src:8; } src_sel0_bit; };
    union { unsigned src_sel1; struct { unsigned dma_flex_en:1; } src_sel1_bit; };
    unsigned clr,sts;
} dma;
static struct { unsigned dt,ctrl2,sts; } spi;
static struct { unsigned idt,clr,scr; } port;
static struct { unsigned CYCCNT; } clock_mock;
static struct { bool initialized,bus_released; } fpga;
static unsigned ticks,ready,stops,err;
static bool streaming,updating;
#define DWT (&clock_mock)
#define DMA1 (&dma)
#define SPI3 (&spi)
#define GPIOB (&port)
#define GPIOC (&port)
#define DMA1_CHANNEL1 (channels+0)
#define DMA1_CHANNEL2 (channels+1)
#define DMA1_CHANNEL3 (channels+2)
#define DMA1_CHANNEL4 (channels+3)
#define DMA1_CHANNEL5 (channels+4)
#define DMA1_CHANNEL6 (channels+5)
#define DMA1_CHANNEL7 (channels+6)
#define DMA_FLEXIBLE_SPI3_RX 13
#define DMA_FLEXIBLE_SPI3_TX 14
#define SPI_I2S_BF_FLAG 128
#define crm_periph_clock_enable(a,b) ((void)0)
#define NVIC_ClearPendingIRQ(a) ((void)0)
#define NVIC_DisableIRQ(a) (ready=0)
#define nvic_irq_enable(a,b,c) (ready=1)
#define pdFALSE 0
#define pdTRUE 1
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
#define __DMB() ((void)0)
#define xTaskGetCurrentTaskHandle() 1
#define vTaskNotifyGiveFromISR(a,b) (assert((a)==1),*(b)=1)
#define portYIELD_FROM_ISR(a) assert(a)
#define StackType_t uint32_t
#define uxTaskGetStackHighWaterMark(t) 64
#define xPortGetMinimumEverFreeHeapSize() 1234
#define xTaskGetTickCount() ticks
#define pdMS_TO_TICKS(t) (t)
#define vTaskDelay(n) (ticks+=(n))
static bool complete_body;
void DMA1_Channel1_IRQHandler(void);
static unsigned wait_body(unsigned ticks_to_wait);
#define ulTaskNotifyTake(a,b) wait_body(b)
#define fw_loader_active() updating
#define stream_active() streaming
#define persist_is_initialized() false
#define persist_get_mode() 0
#define persist_init() ((void)0)
#define persist_set_mode(p) ((void)(p))
#define persist_deinit() ((void)0)
bool fft_is_initialized(void) { return shared_mem_owner()==SHMEM_OWNER_FFT; }
void fft_deinit(void) { shared_mem_release(); }
void fft_restore_after_can(void) { shared_mem_acquire(SHMEM_OWNER_FFT); }
void cl_ui_reset(void) {}
unsigned cl_analog_start(cm_session *s) { assert(s); return err; }
void cl_analog_stop(void) { stops++; }
#ifdef CAN_IMAGE
#include "resident.h"
static unsigned mode,parked;
unsigned rs_request(void) { return mode; }
void rs_park(void) { parked++; }
void rs_reset(unsigned request) { mode=request; }
#endif
#include "../src/drivers/can_listen.c"

static unsigned wait_body(unsigned ticks_to_wait)
{
    ticks+=ticks_to_wait;
    if (complete_body) {
        assert((TX->ctrl & 0x91)==0x11 && (RX->ctrl & 0x91)==0x81);
        assert(TX->dtcnt==RX->dtcnt && TX->dtcnt==512);
        assert(*(uint8_t*)TX->maddr==0xff && (SPI3->ctrl2&3)==3);
        DMA1_Channel1_IRQHandler();
    }
    return 0;
}

static void complete(unsigned tag)
{
    assert(ready && transfer && RX->dtcnt==520 && TX->dtcnt==520);
    assert(*(uint8_t*)TX->maddr==0x31 && (SPI3->ctrl2&3)==3);
    uint8_t *p=(uint8_t*)RX->maddr;
    p[1]=0xc3; p[2]=0x31; p[3]=0xd3;
    p[4]=tag; p[5]=tag>>8; p[6]=0;
    memset(p+8,255,512);
    DWT->CYCCNT+=1000;
    dma.sts=2;
    DMA1_Channel1_IRQHandler();
}

int main(void)
{
    static cm_session trace;
    uint8_t packet[8]={0,0xc3,0x31,0xd3};
#ifdef CAN_IMAGE
    for (unsigned i=0;i<65545;i++) {
        packet[4]=i;
        packet[5]=i>>8;
        bank_header(&trace,packet,i*78643u);
        assert((packet[4]|(packet[5]<<8))==(uint16_t)i);
    }
    assert(!trace.masked_tag && !trace.repaired);
#else
    for (unsigned masked=0;masked<=1;masked++) {
        cm_start(&trace);
        for (unsigned i=0;i<65545;i++) {
            packet[4]=masked ? i&~4u : i;
            packet[5]=i>>8;
            bank_header(&trace,packet,i*78643u);
            assert((packet[4]|(packet[5]<<8))==(uint16_t)i);
        }
        assert(trace.masked_tag==masked && trace.repaired==masked*32772);
        assert(trace.headers[4][4]==(masked ? 0 : 4));
    }
    packet[4]=9; /* Could be 13 after four missing banks. */
    bank_header(&trace,packet,65549u*78643u);
    assert(!packet[3] && !trace.wire_valid);
#endif
    dma.src_sel0=0xabc; dma.src_sel1=0x34;
    uint8_t target[512];
    complete_body=true;
    dma.sts=2;
    assert(!cl_session && spi3_receive_body(target,512));
    assert(!ready && !transfer && !acquired && dma.src_sel0==0xabc && dma.src_sel1==0x34);
    dma.sts=8;
    assert(!spi3_receive_body(target,512));
    complete_body=false;
    assert(!spi3_receive_body(target,512));
    assert(!ready && !transfer && !acquired && dma.src_sel0==0xabc && dma.src_sel1==0x34);
    cl_enter(); assert(!cl_active());
    fpga.initialized=true;
    streaming=true; cl_enter(); assert(!cl_active()); streaming=false;
    updating=true; cl_enter(); assert(!cl_active()); updating=false;
    shared_mem_acquire(SHMEM_OWNER_FFT);
    cl_enter(); cl_poll();
#ifdef CAN_IMAGE
    assert(mode==RS_CAN && parked==1 && !transfer && !cl_session);
    cl_poll();
    assert(cl_state==CL_ENTER && !transfer);
    ticks=750;
    cl_poll();
    assert(cl_state==CL_RUN && transfer);
    /* A cold SPI byte may displace the very first preamble. */
    complete(0);
    uint8_t shifted[]={0,0,0xc3,0x31,0xd3};
    memcpy(cl_session->packets[rd],shifted,sizeof shifted);
    cl_poll();
    assert(cl_state==CL_STOPPED && stops==1 && !transfer);
    assert(cl_session->primed_again && !cl_session->rx.ticks);
    stops=0;
    cl_poll();
#endif
    assert(cl_state==CL_RUN && transfer==1 && !shared_mem_acquire(SHMEM_OWNER_DISPLAY));
    shared_mem_release();
    assert(shared_mem_owner()==SHMEM_OWNER_CAN);
    /* PC0 remains low through a full queue and two discard reads. */
    for(unsigned i=0;i<CM_PACKETS-1;i++) complete(i);
    assert(transfer==2 && cl_session->high_water==CM_PACKETS-1);
    complete(27);
    cl_poll();
    complete(28);
    port.idt=1;
    complete(29);
    assert(!transfer);
    while(wr!=rd) cl_poll();
    assert(cl_session->rx.errors[CR_GAP]==1 && cl_session->rx.missed==8192);
    assert(cl_session->rx.ticks==30*4096);
    uint8_t bank[520];
    assert(cl_copy_bank(bank) && bank[4]==29 && bank[519]==255);
    port.idt=0; cl_ready_irq(); port.idt=1;
    complete(0); cl_poll();
    assert(!cl_copy_bank(bank) && cl_session->rejected==1 && cl_session->bad_run==1);
    port.idt=0; cl_ready_irq(); port.idt=1;
    complete(31); cl_poll();
    assert(cl_copy_bank(bank) && bank[4]==31 && cl_session->bad_run==0);
    assert(cl_session->headers[0][3]==0xd3 && cl_session->header_count==32);
#ifdef CAN_IMAGE
    assert(!cl_session->masked_tag && !cl_session->repaired && cl_session->packed==29);
    port.idt=0; cl_ready_irq(); port.idt=1;
    complete(32);
    memcpy(cl_session->packets[rd],shifted,sizeof shifted);
    cl_poll();
    assert(cl_state==CL_RUN && cl_session->rejected==2 && !stops);
#endif
    port.idt=0; cl_ready_irq();
    assert(transfer);
    cl_request(false,false); cl_poll();
    assert(!ready && !transfer && !spi.ctrl2 && stops==1 && cl_state==CL_STOPPED);
    assert(!cl_copy_bank(bank));
    assert(cl_session->discarded==2 && cl_session->spi_cycles==1000);
    assert(cl_session->stack_free==256 && cl_session->heap_free==1234);
    assert(dma.src_sel0==0xabc && dma.src_sel1==0x34);
    DMA1_Channel1_IRQHandler();
    cl_request(true,false); cl_poll();
    assert(transfer && cl_state==CL_RUN);
    dma.sts=8; DMA1_Channel1_IRQHandler(); cl_poll();
    assert(cl_state==CL_FAULT && cl_error==CL_DMA && !ready);
    port.idt=1; cl_request(true,false); cl_poll();
    ticks+=101; cl_poll();
    assert(cl_state==CL_FAULT && cl_error==CL_TIMEOUT && !ready);
    err=CL_IMAGE; cl_request(true,false); cl_poll();
    assert(cl_state==CL_FAULT && cl_error==CL_IMAGE && !ready);
    cl_request(false,true); cl_poll();
#ifdef CAN_IMAGE
    assert(mode==RS_CAN_RETURN && parked==2 && !transfer);
    cl_poll();
#endif
    assert(!cl_active() && !cl_session && fft_is_initialized());
    puts("CAN driver: DMA queue, discard, pause, recovery, timeout and ownership OK");
}
