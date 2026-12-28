#ifdef CAN_LISTEN
#include "can_listen.h"
#include "shared_mem.h"
#ifndef CAN_PORT_TEST
#include "fpga.h"
#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "task.h"
#include "stream.h"
#ifdef CAN_IMAGE
#include "resident.h"
#endif
#include "fw_loader.h"
#include "persistence.h"
#endif
#include <string.h>

_Static_assert(sizeof(cm_session)<=SHMEM_POOL_SIZE,"CAN session exceeds shared pool");
volatile uint8_t cl_state, cl_error;
cm_session *cl_session;
static volatile uint8_t wanted;
static TaskHandle_t reader;
static volatile uint8_t wr, rd, transfer, enabled, failed;
static uint32_t src0, src1, spi_begin;
static bool acquired, restore_fft, restore_persist;
static persist_mode_t persist_previous;
static TickType_t last_bank, last_break;

/* Last consumed bank. With a one-slot-empty ring, DMA cannot start a
 * write at rd-1: that would advance wr to rd, so it uses the discard
 * buffer instead. Mask scheduling only for the copy, never USB I/O. */
bool cl_copy_bank(uint8_t *dst)
{
    taskENTER_CRITICAL();
    bool ok=cl_state==CL_RUN && cl_session && cl_session->rx.tagged;
    if (ok) memcpy(dst,cl_session->packets[(rd+CM_PACKETS-1)%CM_PACKETS],520);
    taskEXIT_CRITICAL();
    return ok;
}

void cl_enter(void)
{
    if (!fpga.initialized || fpga.bus_released || cl_active() || stream_active() || fw_loader_active()) return;
#ifdef RS3_SCOPE
    if(rs_valid(RS_CAN_APP) && rs_valid(RS_CANFPGA) && fpga_acq_pause()) {
        rs_park();
        rs_reset(RS_CAN);
    }
    return;
#endif
    cl_ui_reset();
    wanted=CL_RUN;
    cl_error=CL_READY;
    cl_state=CL_ENTER;
}

#ifdef RS3_CAN
volatile unsigned rs_can_target=RS_CAN_RETURN;
#endif
void cl_request(bool run, bool leave)
{
    if (leave) wanted=CL_LEAVE;
    else if (wanted!=CL_LEAVE) wanted=run ? CL_RUN : CL_STOPPED;
}

#include "spi3_dma.inc"
/* Must be called from either IRQ, or with both masked. Low PC0 can span
 * consecutive banks, so check level after each completion as well. If the
 * queue fills, drain into the spare buffer and let the next tag expose loss. */
void cl_ready_irq(void)
{
    if (!enabled || transfer || failed || (GPIOC->idt & 1u)) return;
    uint8_t next=(wr+1)%CM_PACKETS;
    transfer=next==rd ? 2 : 1;
    RX->maddr=(uintptr_t)cl_session->packets[transfer==2 ? CM_PACKETS : wr];
    RX->dtcnt=TX->dtcnt=520;
    DMA1->clr=0xff;
    spi_begin=DWT->CYCCNT;
    GPIOB->clr=1u<<6;
    RX->ctrl=(3u<<12)|(1u<<7)|(1u<<3)|(1u<<1)|1u;
    TX->ctrl=(2u<<12)|(1u<<4)|1u;
    SPI3->ctrl2 |= 3u;
}

/* The instrument image on the bench emitted 0,1,2,3,0,1,2,3,8,...
 * in CAN mode. Recognize this exact startup signature, never assume it
 * for a future image. Track every transfer including queue discards.
 * The FPGA produces a bank every 78643 cycles (240 MHz * 4096 / 12.5M).
 * A four-bank loss aliases bit 2, so never bridge a delayed completion.
 * Do not change any sample bits or relax the decoder's tag/CRC checks. */
static void bank_header(cm_session *s, uint8_t *p, uint32_t now)
{
    unsigned n=s->header_count;
    if (n<32) {
        memcpy(s->headers[n],p,8);
        s->header_count=n+1;
    }
    if (p[1]!=0xc3 || p[2]!=0x31 || p[3]!=0xd3) {
        s->wire_valid=false;
        return;
    }
#ifdef CAN_IMAGE
    /* v2 and later carry the complete counter. Never infer a missing tag. */
    (void)now;
#else
    uint16_t tag=p[4]|((uint16_t)p[5]<<8);
    uint32_t elapsed=now-s->last_cycle;
    s->last_cycle=now;
    if (n==4 && !tag && elapsed>39000 && elapsed<118000) {
        s->masked_tag=true;
        for (unsigned i=0;i<4;i++) {
            const uint8_t *h=s->headers[i];
            if (h[1]!=0xc3 || h[2]!=0x31 || h[3]!=0xd3 || h[4]!=i || h[5])
                s->masked_tag=false;
        }
    }
    if (tag&4) s->masked_tag=false;
    if (s->masked_tag && s->wire_valid) {
        uint16_t expected=s->wire_tag+1;
        if (elapsed>=157286u) {
            /* The sequence is ambiguous. Invalidate this packet so the
             * consumer records a gap and discards any partial frame. */
            p[3]=0;
            s->wire_valid=false;
            return;
        }
        if ((tag^expected)==4) {
            p[4]|=4;
            tag=expected;
            s->repaired++;
        }
    }
    s->wire_tag=tag;
    s->wire_valid=true;
#endif
}

void DMA1_Channel1_IRQHandler(void)
{
    uint32_t flags=DMA1->sts;
    if (!transfer) { DMA1->clr=0xff; return; }
    if (!finish_bus() || (flags & 0x8a)!=2) failed=1;
    if (body_active) {
        __DMB();
        transfer=0;
        BaseType_t wake=pdFALSE;
        vTaskNotifyGiveFromISR(reader,&wake);
        portYIELD_FROM_ISR(wake);
        return;
    }
#if !defined(RS3_SCOPE) && !defined(RS3_RADIO)
    uint32_t duration=DWT->CYCCNT-spi_begin;
    if (duration>cl_session->spi_cycles) cl_session->spi_cycles=duration;
    if (!failed)
        bank_header(cl_session,cl_session->packets[transfer==2 ? CM_PACKETS : wr],spi_begin);
    if (!failed && transfer==2) cl_session->discarded++;
    if (!failed && transfer==1) {
        __DMB();
        wr=(wr+1)%CM_PACKETS;
        unsigned n=(wr+CM_PACKETS-rd)%CM_PACKETS;
        if (n>cl_session->high_water) cl_session->high_water=n;
    }
    transfer=0;
    cl_ready_irq();
    BaseType_t wake=pdFALSE;
    vTaskNotifyGiveFromISR(reader,&wake);
    portYIELD_FROM_ISR(wake);
#endif
}

static void stop(void)
{
    if (!acquired) return;
    taskENTER_CRITICAL();
    enabled=0;
    restore_bus();
    taskEXIT_CRITICAL();
    cl_analog_stop();
    /* Scan unused stack only while capture is quiescent. */
    cl_session->stack_free=uxTaskGetStackHighWaterMark(NULL)*sizeof(StackType_t);
    cl_session->heap_free=xPortGetMinimumEverFreeHeapSize();
}

static void fault(unsigned code)
{
    stop();
    cl_error=code;
    wanted=CL_STOPPED;
    cl_state=CL_FAULT;
}

/* Called only by the existing acquisition task at a complete SPI transaction
 * boundary. Never touch a bank still owned by DMA, including while stopping. */
void cl_poll(void)
{
#ifdef CAN_IMAGE
    if (wanted!=CL_LEAVE && rs_request()!=RS_CAN) {
        rs_park();
        rs_reset(RS_CAN);
        return;
    }
#endif
    if (wanted==CL_LEAVE) {
        stop();
#ifdef CAN_IMAGE
        if (rs_request()==RS_CAN) {
            rs_park();
#ifdef RS3_CAN
            rs_reset(rs_can_target);
#else
            rs_reset(RS_CAN_RETURN);
#endif
            return;
        }
#endif
        cl_state=CL_LEAVE;
        if (cl_session) {
            shared_mem_release_can();
#ifndef RS3_CAN
            if (restore_fft) fft_restore_after_can();
            else if (restore_persist) {
                persist_init();
                persist_set_mode(persist_previous);
            }
#endif
        }
        cl_session=NULL;
        cl_state=CL_OFF;
        return;
    }
    if (cl_state==CL_ENTER) {
#ifdef CAN_IMAGE
        /* Match the cold-start splash interval. On this board an early
         * conversion can latch CLIP before the analog path has settled.
         * Resume and session resets do not pass through CL_ENTER. */
        if (xTaskGetTickCount()<pdMS_TO_TICKS(750)) {
            vTaskDelay(pdMS_TO_TICKS(5));
            return;
        }
#endif
        reader=xTaskGetCurrentTaskHandle();
#ifdef RS3_CAN
        if(!shared_mem_is_free()) { fault(CL_MEMORY); return; }
#else
        restore_fft=shared_mem_owner()==SHMEM_OWNER_FFT && fft_is_initialized();
        restore_persist=persist_is_initialized();
        if (restore_fft) fft_deinit();
        else if (restore_persist) {
            persist_previous=persist_get_mode();
            persist_deinit();
        } else if (!shared_mem_is_free()) { fault(CL_MEMORY); return; }
#endif
        cl_session=(cm_session *)shared_mem_acquire(SHMEM_OWNER_CAN);
        if (!cl_session) { fault(CL_MEMORY); return; }
        cm_start(cl_session);
        cl_state=CL_STOPPED;
    }
    if (wanted==CL_STOPPED) {
        if (cl_state==CL_RUN) { stop(); cl_state=CL_STOPPED; }
        vTaskDelay(pdMS_TO_TICKS(5));
        return;
    }
    cm_session *s=cl_session;
    if (!s) { fault(CL_MEMORY); return; }
    if (cl_state!=CL_RUN) {
        if (!reserve()) { fault(CL_DMA); return; }
        unsigned err=cl_analog_start(s);
        if (err) { fault(err); return; }
        cm_resume(s);
        s->header_count=s->bad_run=0;
        s->masked_tag=s->wire_valid=false;
        last_bank=last_break=xTaskGetTickCount();
        cl_error=CL_READY;
        cl_state=CL_RUN;
        taskENTER_CRITICAL();
        enabled=1;
        cl_ready_irq();
        taskEXIT_CRITICAL();
    }
    if (failed) { fault(CL_DMA); return; }
    if (rd==wr) {
        if (xTaskGetTickCount()-last_bank>pdMS_TO_TICKS(100)) { fault(CL_TIMEOUT); return; }
        taskENTER_CRITICAL();
        cl_ready_irq();
        taskEXIT_CRITICAL();
        if (!ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(1))) last_break=xTaskGetTickCount();
        return;
    }
    __DMB();
    uint32_t begin=DWT->CYCCNT;
#ifdef CAN_IMAGE
    /* On the first DMA after reset a pending SPI byte has occasionally
     * shifted the entire preamble by one. Re-arm once before publishing
     * any sample. Never splice a partial bank or forgive a mid-run gap. */
    const uint8_t *p=s->packets[rd];
    if (!s->encoded && !s->packed && !s->rejected && !s->primed_again &&
        p[1]!=0xc3 && p[2]==0xc3 && p[3]==0x31 && p[4]==0xd3) {
        stop();
        s->primed_again=1;
        cl_state=CL_STOPPED;
        vTaskDelay(pdMS_TO_TICKS(20));
        return;
    }
#endif
    /* A rejected header breaks the decoder epoch. Discard its payload,
     * then require a fresh frame start. Persistent faults still stop DMA. */
    if (!cr_bank(&s->rx,s->packets[rd])) {
        s->rejected++;
        if (++s->bad_run>=3) { fault(CL_DMA); return; }
    } else {
        s->bad_run=0;
        if (s->packets[rd][6]&2) s->encoded++;
        else s->packed++;
    }
    uint32_t elapsed=DWT->CYCCNT-begin;
    if (elapsed>s->worst_cycles) s->worst_cycles=elapsed;
    __DMB();
    rd=(rd+1)%CM_PACKETS;
    last_bank=xTaskGetTickCount();
    /* A noisy line can keep the higher priority reader runnable indefinitely.
     * Reserve a tick for the UI and watchdog even under overload. The input
     * queue has 27 bank times (8.85 ms) of elasticity. */
    if (last_bank-last_break>=pdMS_TO_TICKS(20)) {
        vTaskDelay(1);
        last_break=xTaskGetTickCount();
    }
}
#endif
