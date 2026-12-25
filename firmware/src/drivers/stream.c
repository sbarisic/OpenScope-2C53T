#ifdef CH1_STREAM
#ifndef STREAM_TEST
#include "at32f403a_407.h"
#include "at32f403a_407_crc.h"
#ifndef STREAM_SW_CRC
#define STREAM_HW_CRC 1
#endif
#define cycles() DWT->CYCCNT
#else
#define cycles() 0u
#endif
#include "stream_wire.h"
#ifdef STREAM_TEST
#include "stream_clock.h"
#else
#include "FreeRTOS.h"
#include "task.h"
#endif
#include <string.h>

/* One producer (FPGA task), one consumer (USB ISR, or the same pump
 * with the USB interrupt masked). USB FS copies each chunk into PMA.
 * Keep a control slot free even if every data slot is occupied. */
#define SLOTS 16u
typedef struct {
    uint8_t bytes[STREAM_BYTES];
    uint16_t length;
} frame_t;
static frame_t queue[SLOTS];
static volatile unsigned head, tail, offset;
static volatile TickType_t last_tx;
static volatile bool selected, leave;
static stream_view_t view;
static uint64_t next_sample, fpga_lost, host_lost;
static uint32_t sequence;
static uint8_t flags, source, version=1, codecs;
static struct {
    uint32_t blocks, spi_max, pack_max, peak, compressed;
    uint32_t crc_cycles, reference_cycles;
    volatile uint32_t joined;
    volatile uint32_t busy, usb_max, last_usb;
} perf;

unsigned stream_caps(uint8_t *p, unsigned ver, unsigned mode)
{
    const uint8_t legacy[]={1, mode, 1, 3, 0x90,0xd0,3,0,0,2,0xff,3};
    memcpy(p,legacy,sizeof legacy);
    if (ver!=2) return sizeof legacy;
    p[0]=2;
    str_put(p+4,STREAM_CLOCK,4);
#ifdef STREAM_BITMAP
    p[12]=3;
#else
    p[12]=1;
#endif
    /* Raw always allowed, bitmap optional. */
    p[13]=39;
    for (unsigned i=0;i<39;i++) p[14+i]=50-i;
    /* A rebuild invalidates PC qualification even if the divisor list
     * is unchanged. This token is an identity hint, not authentication. */
    static const char build[]=__DATE__ " " __TIME__;
    uint32_t token=0;
    for (unsigned i=0;i<sizeof build;i++) token=token*33u+(unsigned char)build[i];
    str_put(p+53,token,4);
    return STREAM_MAX_CAPS;
}
typedef struct {
    uint8_t cmd, n, data[9];
} request_t;
static request_t inbox;
static volatile bool posted;
static TickType_t last_rx, last_block, benchmark_start;
static bool hw_on;

bool stream_active(void)
{
    return selected;
}
void stream_enter(void)
{
    taskENTER_CRITICAL();
    if (!selected) {
        view = (stream_view_t){.mode = STR_WAIT};
#ifdef STREAM_HW_CRC
        crm_periph_clock_enable(CRM_CRC_PERIPH_CLOCK,TRUE);
        CRC->ctrl=0;
        CRC->poly=0x04c11db7u;
        CRC->idt=~0u;
#endif
        posted = false;
        leave = false;
        selected = true;
    }
    taskEXIT_CRITICAL();
}
static volatile TickType_t leave_started;
bool stream_exit_delayed(void)
{
    return selected && leave && xTaskGetTickCount()-leave_started >= 1500u;
}
void stream_exit(void)
{
    if (!leave) leave_started=xTaskGetTickCount();
    leave = true;
}
stream_view_t stream_view(void)
{
    taskENTER_CRITICAL();
    stream_view_t copy = view;
    taskEXIT_CRITICAL();
    return copy;
}

void stream_usb_irq(void)
{
    if (head == tail)
        return;
    frame_t *f = &queue[tail];
    unsigned n = f->length - offset;
    if (n > 64)
        n = 64;
    /* CDC is a byte stream. Join an existing short DATA tail to a
     * queued DATA header when behind, without waiting for another bank.
     * Keep control frames separate. Avoid leaving an exact multiple of
     * 64 at the end of the last frame (no short packet to wake a read).
     * The AT32 FS driver copies each accepted chunk into endpoint PMA. */
    unsigned extra=0;
    uint8_t *packet=f->bytes+offset;
    static uint8_t joined[64] __attribute__((aligned(4)));
    unsigned next=(tail+1u)%SLOTS;
    if (n<64 && next!=head && f->bytes[1]==STR_DATA && f->bytes[4]==2 &&
        queue[next].bytes[1]==STR_DATA && queue[next].length>64 &&
        (queue[next].length+n)%64) {
        extra=64-n;
        memcpy(joined,packet,n);
        memcpy(joined+n,queue[next].bytes,extra);
        packet=joined;
    }
    if (!stream_usb_push(packet, n+extra)) {
        perf.busy++;
        return;
    }
    uint32_t now=cycles(), delay=now-perf.last_usb;
    if (perf.last_usb && delay>perf.usb_max) perf.usb_max=delay;
    perf.last_usb=now;
    last_tx = xTaskGetTickCountFromISR();
    offset += n;
    if (offset == f->length) {
        offset=extra;
        if (extra) perf.joined++;
        tail=next;
    }
}

static unsigned room(void)
{
    return (tail + SLOTS - head - 1) % SLOTS;
}
static void submit(unsigned n)
{
    queue[head].length = n;
    taskENTER_CRITICAL();
    if (head == tail) {
        last_tx = xTaskGetTickCount();
        perf.last_usb=0;
    }
    head = (head + 1) % SLOTS;
    stream_usb_irq();
    taskEXIT_CRITICAL();
}
static void flush_queue(void)
{
    taskENTER_CRITICAL();
    head = tail = offset = 0;
    taskEXIT_CRITICAL();
}
static void state(uint8_t reason)
{
    if (!room())
        return;
    uint8_t *f = queue[head].bytes, *p = f + 4;
    memset(p, 0, 44);
    p[0] = version;
    p[1] = view.mode;
    p[2] = reason;
    p[3] = source;
    str_put(p + 4, view.session, 4);
    str_put(p + 8, view.session, 4);
    p[12] = view.range;
    p[13] = view.ac;
    /* V1 reserved bytes. ADC stream bypasses the MCU record offset. */
    if (view.mode == STR_LIVE && !source && !view.ac)
        str_put(p + 14, stream_hw_zero_q8(), 2);
    str_put(p + 16, next_sample, 8);
    str_put(p + 24, fpga_lost, 8);
    str_put(p + 32, host_lost, 8);
    str_put(p + 40, view.faults, 4);
    if (version==2) {
        str_put(p+44,STREAM_CLOCK,4);
        p[48]=view.divisor;
        p[49]=codecs;
    }
    submit(str_wrap(f, STR_STATE, version==2 ? 50 : 44));
}
static void stop(uint8_t mode)
{
    if (hw_on)
        stream_hw_stop();
    hw_on = false;
    view.mode = mode;
}
void stream_request(uint8_t cmd, const uint8_t *p, uint16_t n)
{
    taskENTER_CRITICAL();
    if (selected && !posted) {
        inbox.cmd = cmd;
        inbox.n = n <= sizeof inbox.data ? n : 0;
        memset(inbox.data, 0, sizeof inbox.data);
        if (inbox.n)
            memcpy(inbox.data, p, n);
        posted = true;
    }
    taskEXIT_CRITICAL();
}
static void nak(uint8_t code)
{
    if (room()) {
        queue[head].bytes[4] = code;
        submit(str_wrap(queue[head].bytes, 0x82, 1));
    }
}
/* Compare the complete 536-byte body against the original reflected
 * recurrence before starting acquisition. The old code is only an
 * integrity reference, never a second production path. */
static bool crc_check(void)
{
    uint8_t *p=queue[head].bytes;
    for (unsigned i=0;i<536;i++) p[i]=(uint8_t)(i*151+71);
    uint32_t start=cycles(), c=~0u;
    for (unsigned i=0;i<536;i++) {
        c^=p[i];
        for (int j=0;j<8;j++) c=(c>>1)^((0u-(c&1u))&0xedb88320u);
    }
    perf.reference_cycles=cycles()-start;
    start=cycles();
    uint32_t fast=str_crc(p,536);
    perf.crc_cycles=cycles()-start;
    return fast==~c && str_crc((const uint8_t *)"123456789",9)==0xcbf43926u;
}

static void command(request_t r)
{
    uint32_t id = str_get(r.data);
    if (r.cmd == STR_CAPS && r.n == 1 && (r.data[0] == 1 || r.data[0]==2)) {
        uint8_t *f = queue[head].bytes;
        submit(str_wrap(f, STR_CAPS_R, stream_caps(f+4,r.data[0],view.mode)));
        return;
    }
    if (!id) {
        nak(13);
        return;
    }
    if (r.cmd == STR_START && (r.n == 6 || r.n == 7 || r.n == 9)) {
        uint8_t v=r.n==9 ? 2 : 1, d=v==2?r.data[7]:50, mask=v==2?r.data[8]:1;
#ifndef STREAM_BITMAP
        if (mask!=1) { nak(13); return; }
#endif
        if (d<12 || d>50 || (mask!=1 && mask!=3)) { nak(13); return; }
        uint8_t src = r.data[6]; /* 0 ADC, 1 FPGA, 2 MCU, 3 MCU +20% */
        if (r.data[4] >= 10 || r.data[5] > 1 || src > 3) {
            nak(13);
            return;
        }
        if (view.mode == STR_LIVE) {
            if (id != view.session || view.range != r.data[4] || view.ac != r.data[5] ||
                src != source || version!=v || d!=view.divisor || mask!=codecs) {
                nak(8);
                return;
            }
            last_rx = xTaskGetTickCount();
            state(0);
            return;
        }
        if (id == view.session) {
            nak(13);
            return;
        }
        memset(&perf,0,sizeof perf);
        if (!crc_check()) { nak(14); return; }
        version=v;
        codecs=mask;
        source = src;
        view = (stream_view_t){STR_WAIT, r.data[4], r.data[5], id, 0, 0, src, d};
        flags = sequence = 0;
        next_sample = fpga_lost = host_lost = 0;
        if (src < 2) {
            if (!stream_hw_start(view.range, view.ac, src == 1, d, mask==3)) {
                stop(STR_ERROR);
                state(4);
                return;
            }
            hw_on = true;
        }
        last_rx = last_block = benchmark_start = xTaskGetTickCount();
        view.mode = STR_LIVE;
        state(0);
        return;
    }
    if (id != view.session || r.n != 4) {
        nak(13);
        return;
    }
    if (version==2 && r.cmd==STR_STATS) {
        uint8_t *f=queue[head].bytes;
        uint32_t fields[]={id,perf.blocks,perf.spi_max,perf.pack_max,perf.peak,
                           perf.compressed,perf.busy,perf.usb_max,perf.joined,
                           perf.crc_cycles,perf.reference_cycles};
        memcpy(f+4,fields,sizeof fields);
        submit(str_wrap(f,STR_STATS_R,sizeof fields));
        return;
    }
    if (r.cmd == STR_STOP)
        stop(STR_WAIT);
    else if (r.cmd != STR_STATUS) {
        nak(9);
        return;
    }
    last_rx = xTaskGetTickCount();
    state(0);
}

static void drain(void)
{
    unsigned free_slots=room();
    bool full=free_slots<2;
    uint16_t stored=STREAM_N;
    uint32_t begin=cycles();
    /* room() reserves the head sentinel even at zero free slots. Only
     * submit() publishes it to the USB ISR, which stops at head. Read the
     * FPGA block here even on overflow to maintain tag/loss accounting.
     * The full path never submits it, so no separate discard RAM is needed. */
    uint8_t *f = queue[head].bytes, *data = f + 28;
    uint16_t expected = (uint16_t)(next_sample / STREAM_N);
    if (source >= 2) {
        for (unsigned i = 0; i < STREAM_N; i++)
            data[i] = (uint8_t)(i ^ expected ^ (i >> 8));
    } else {
        uint16_t tag;
        if (!stream_hw_read(&tag, data, &stored, codecs==3)) {
            stop(STR_ERROR);
            state(4);
            return;
        }
        /* A wrap at divisor 12 takes 32.2 s. Bound the accepted forward
         * jump by the elapsed sample budget plus two outstanding banks. */
        uint16_t missing = (uint16_t)(tag - expected);
        if (missing && missing > 2u+(xTaskGetTickCount()-last_block+1u)*12500u/(view.divisor*STREAM_N)) {
            stop(STR_ERROR);
            state(4);
            return;
        }
        if (missing) {
            unsigned n = missing * STREAM_N;
            flags |= 1;
            next_sample += n;
            fpga_lost += n;
            view.drops += n;
        }
    }
    uint32_t dt=cycles()-begin;
    if (dt>perf.spi_max) perf.spi_max=dt;
    perf.blocks++;
    if (stored<STREAM_N) perf.compressed++;
    if (full) {
        host_lost += STREAM_N;
        view.drops += STREAM_N;
        flags |= 2;
    } else {
        begin=cycles();
        unsigned len=str_frame(f,view.session,next_sample,sequence++,flags | (source ? 4 : 0),version,stored);
        dt=cycles()-begin;
        if (dt>perf.pack_max) perf.pack_max=dt;
        if (SLOTS-free_slots>perf.peak) perf.peak=SLOTS-free_slots;
        submit(len);
        flags = 0;
    }
    next_sample += STREAM_N;
    last_block = xTaskGetTickCount();
}

void stream_poll(void)
{
    TickType_t now;
    bool online = stream_usb_online();
    if (leave) {
        stop(STR_OFF);
        if (online)
            state(1);
        for (unsigned i = 0; i < 75 && head != tail && online; i++)
            vTaskDelay(1);
        flush_queue();
        selected = false;
        return;
    }
    /* Read the clock after the ISR timestamp. An interrupt between two
     * independent reads must not turn a future tick into a wrapped timeout. */
    TickType_t tx_tick = last_tx;
    if (!online || (head != tail && (TickType_t)(xTaskGetTickCount() - tx_tick) > 500)) {
        if (view.mode == STR_LIVE)
            view.faults++;
        stop(STR_WAIT);
        flush_queue();
        posted = false;
        if (online)
            stream_usb_stalled();
        vTaskDelay(2);
        return;
    }
    if (posted && room()) {
        taskENTER_CRITICAL();
        request_t r = inbox;
        posted = false;
        taskEXIT_CRITICAL();
        command(r);
    }
    now = xTaskGetTickCount();
    if (view.mode == STR_LIVE) {
        if (now - last_rx > 3000 || now - last_block > 500) {
            stop(STR_ERROR);
            state(3);
        } else if (source >= 2) {
            /* Pace from elapsed milliseconds, including the fractional block. */
            uint64_t due = (uint64_t)(now - benchmark_start) * (source == 3 ? 15000u : 12500u) / view.divisor;
            if (next_sample + STREAM_N <= due) {
                drain();
                return;
            }
        } else if (stream_hw_ready()) {
            drain();
            return;
        }
    }
    ulTaskNotifyTake(pdTRUE, 1);
}
#endif
