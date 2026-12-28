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
#include "stream_pack.h"
#include "stream_binary.h"
#ifdef STREAM_BITMAP
#include "stream_predict.h"
#endif
#include "stream_period.h"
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
#define SLOTS STREAM_SLOTS
typedef struct {
    uint8_t bytes[STREAM_BYTES+1]; /* vendor PMA reads whole halfwords */
    uint16_t length;
} frame_t;
#ifdef STREAM_BITMAP
#include "shared_mem.h"
/* The instrument and stream now have separate boots. Only claim this
 * storage on the streaming side, after the instrument task is gone. */
_Static_assert(SLOTS*sizeof(frame_t)<=SHMEM_POOL_SIZE,"USB stream queue exceeds DSP pool");
static frame_t *queue;
#else
static frame_t queue[SLOTS];
#endif
static volatile unsigned head, tail, offset;
static volatile TickType_t last_tx;
static volatile bool selected, leave;
static stream_view_t view;
static uint64_t next_sample, fpga_lost, host_lost;
static uint32_t sequence;
static uint8_t flags, source, version=1, codecs;
static uint8_t grouping;
#ifdef STREAM_BITMAP
static struct {
    uint64_t first;
    unsigned count, length;
    uint8_t flags;
} group;
#endif
static struct {
    uint32_t blocks, spi_max, pack_max, peak, compressed;
    uint32_t crc_cycles, reference_cycles;
    volatile uint32_t joined;
    volatile uint32_t busy, usb_max, last_usb;
} perf;

unsigned stream_caps(uint8_t *p, unsigned ver, unsigned mode, unsigned extended)
{
    const uint8_t legacy[]={1, mode, 1, 3, 0x90,0xd0,3,0,0,2,0xff,3};
    memcpy(p,legacy,sizeof legacy);
    if (ver!=2) return sizeof legacy;
    p[0]=2;
    str_put(p+4,STREAM_CLOCK,4);
#ifdef STREAM_BITMAP
    p[12]=(mode==STR_IMAGE_ERROR || mode==STR_LOADING || mode==STR_RESTORING)?1:255;
#else
    p[12]=1;
#endif
    /* Original V2 parsers have a 57-byte ceiling. Only extend the list
     * for a client which explicitly requested the larger response. */
    p[13]=extended && (p[12]&2) ? (extended>=2 ? 49 : 48) : 39;
    for (unsigned i=0;i<p[13];i++) p[14+i]=50-i;
    /* A rebuild invalidates PC qualification even if the divisor list
     * is unchanged. This token is an identity hint, not authentication. */
    static const char build[]=__DATE__ " " __TIME__;
    uint32_t token=0;
    for (unsigned i=0;i<sizeof build;i++) token=token*33u+(unsigned char)build[i];
    unsigned end=14+p[13];
    if (extended>=3) p[end++]=p[12]==255 ? (extended==7 ? 59 : extended==6 ? 27 : extended==5 ? 11 : extended==4 ? 4 : 3) : 0;
    str_put(p+end,token,4);
    return end+4;
}
typedef struct {
    uint8_t cmd, n, data[10];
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
#ifdef STREAM_BITMAP
        view = (stream_view_t){.mode = STR_LOADING};
#else
        view = (stream_view_t){.mode = STR_WAIT};
#endif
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
#if defined(STREAM_BITMAP) && !defined(STREAM_TEST)
/* Keep acquisition parked if the image or capture RAM check fails.
 * Only an explicit exit may retry, never a self-triggered reset loop. */
void stream_boot_failed(void)
{
    stream_enter();
    queue=(frame_t *)shared_mem_acquire(SHMEM_OWNER_STREAM);
    view.mode=STR_IMAGE_ERROR;
    view.faults++;
}
#endif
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

static inline bool stream_data_frame(const frame_t *f)
{
    return f->bytes[1]==STR_COMPACT || f->bytes[1]==STR_GROUP ||
           (f->bytes[1]==STR_DATA && f->bytes[4]==2);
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
    if (n<64 && next!=head && stream_data_frame(f) && stream_data_frame(&queue[next]) &&
        queue[next].length>64-n && (queue[next].length+n)%64) {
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
#ifdef STREAM_BITMAP
    if (!queue) return 0;
#endif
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
#ifdef STREAM_BITMAP
/* A partial group owns the unpublished head. Finish it before a control
 * reply, a gap or a conventional bank. The ISR sees only sealed frames. */
_Static_assert(2*STR_PREDICT_MAX<=STREAM_N,"predictor pair too large");
_Static_assert(STR_GROUP_MAX*STR_PAIR_MAX <= STREAM_N,"group body too large");
static void finish_group(void)
{
    if (!group.count) return;
    uint8_t *f=queue[head].bytes, *p=f+4;
    str_put(p,view.session,4);
    str_put(p+4,group.first|group.flags|((group.count-1u)<<4),8);
    str_put(p+12+group.length,str_crc(p,12+group.length),4);
    submit(str_wrap(f,STR_GROUP,16+group.length));
    group.count=group.length=0;
}
#else
#define finish_group() ((void)0)
#endif
static void flush_queue(void)
{
    taskENTER_CRITICAL();
    head = tail = offset = 0;
#ifdef STREAM_BITMAP
    group.count=group.length=0;
#endif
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
    if (grouping) p[50]=grouping;
    submit(str_wrap(f, STR_STATE, grouping ? 51 : version==2 ? 50 : 44));
}
static void stop(uint8_t mode)
{
    finish_group();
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
    unsigned extended=r.n==2 && r.data[0]==2 && r.data[1]<=7 ? r.data[1] : 0;
    if (r.cmd == STR_CAPS && (extended || (r.n==1 && (r.data[0]==1 || r.data[0]==2)))) {
        uint8_t *f = queue[head].bytes;
        submit(str_wrap(f, STR_CAPS_R, stream_caps(f+4,r.data[0],view.mode,extended)));
        return;
    }
#ifdef RS3_SCOPE
    /* Only the binary stream owner may answer while it owns CDC. */
    if(r.cmd==0x36 && r.n==10 && id==view.session && id && r.data[4]==3) {
        uint8_t *f=queue[head].bytes;
        memcpy(f+4,r.data,10);
        f[14]=r.data[5]==0?0:1; /* status, or BUSY for heavyweight requests */
        f[15]=view.mode;
        str_put(f+16,view.drops,4);
        str_put(f+20,view.faults,4);
        str_put(f+24,str_crc(f+4,20),4);
        submit(str_wrap(f,0xa7,24));
        return;
    }
#endif
    if (view.mode==STR_IMAGE_ERROR) {
        nak(15);
        return;
    }
    if (!id) {
        nak(13);
        return;
    }
    if (r.cmd == STR_START && (r.n == 6 || r.n == 7 || r.n == 9 || r.n == 10)) {
        uint8_t v=r.n>=9 ? 2 : 1, d=v==2?r.data[7]:50, mask=v==2?r.data[8]:1;
#ifndef STREAM_BITMAP
        if (mask!=1 || d<12 || r.data[6]>3) { nak(13); return; }
#endif
        if (d<2 || d>50 || (d==2 && !(mask&64)) || !mask || (mask & (mask+1u))) { nak(13); return; }
        uint8_t src = r.data[6]; /* 0 ADC, 1 FPGA, 2 MCU, 3 MCU +20%, 4 runs, 5 triangle, 6 packed ramp */
        uint8_t grouped=r.n==10 ? r.data[9] : 0;
        bool group_rate=grouped==4 ? d>=5 && d<=11 : (grouped==1 || grouped==3 || grouped==11 || grouped==27 || grouped==59) && d==2;
        if (r.n==10 && (!group_rate || mask!=255 || src!=0)) {
            nak(13);
            return;
        }
        if (r.data[4] >= 10 || r.data[5] > 1 || src > 6 || (src==6 && !(mask&32)) || (src==5 && !(mask&8)) || (src==4 && !(mask&2))) {
            nak(13);
            return;
        }
        if (view.mode == STR_LIVE) {
            if (id != view.session || view.range != r.data[4] || view.ac != r.data[5] ||
                src != source || version!=v || d!=view.divisor || mask!=codecs || grouped!=grouping) {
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
        grouping=grouped;
        source = src;
        view = (stream_view_t){STR_WAIT, r.data[4], r.data[5], id, 0, 0, src, d};
        flags = sequence = 0;
        next_sample = fpga_lost = host_lost = 0;
        if (src < 2 || src>=4) {
            if (!stream_hw_start(view.range, view.ac, src, d, mask)) {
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
    unsigned target=head;
#ifdef STREAM_BITMAP
    if (group.count && free_slots<3) {
        finish_group();
        free_slots=room();
        target=head;
    }
    if (group.count) target=(head+1u)%SLOTS;
#endif
    bool full=free_slots<2;
    uint16_t stored=STREAM_N;
    uint8_t prediction=0;
    uint32_t begin=cycles();
    /* room() reserves the head sentinel even at zero free slots. Only
     * submit() publishes it to the USB ISR, which stops at head. Read the
     * FPGA block here even on overflow to maintain tag/loss accounting.
     * The full path never submits it, so no separate discard RAM is needed. */
    uint8_t *f = queue[target].bytes, *data = f + ((codecs&4) ? 16 : 28);
    uint16_t expected = (uint16_t)(next_sample / STREAM_N);
    if (source==2 || source==3) {
        for (unsigned i = 0; i < STREAM_N; i++)
            data[i] = (uint8_t)(i ^ expected ^ (i >> 8));
    } else {
        uint16_t tag;
        bool read_ok=stream_hw_read(&tag, data, &stored, (codecs&2)!=0, &prediction);
        if (!read_ok || (prediction && !(codecs&8))) {
            /* Never submit a suspect bank. V1 uses its original generic
             * error. V2 distinguishes transfer, tag and codec faults. */
            stop(STR_ERROR);
            state(version==2 ? (read_ok ? 7 : 5) : 4);
            return;
        }
        /* A wrap at divisor 2 takes 5.37 s. Bound the accepted forward
         * jump by the elapsed sample budget plus the outstanding banks. */
        uint16_t missing = (uint16_t)(tag - expected);
        if (missing && missing > 8u+(xTaskGetTickCount()-last_block+1u)*12500u/(view.divisor*STREAM_N)) {
            stop(STR_ERROR);
            state(version==2 ? 6 : 4);
            return;
        }
        if (missing) {
            finish_group();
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
#ifdef STREAM_BITMAP
        static uint8_t scratch[STREAM_N];
        if (grouping) {
            uint8_t pair[STR_PAIR_MAX];
            unsigned bytes=0;
            if (prediction==1)
                bytes=grouping==4 ? str_predict(data,stored,scratch)
                                  : str_binary(data,stored,scratch,pair,grouping);
            if (bytes) {
                if (!group.count) {
                    group.first=next_sample;
                    group.flags=flags;
                }
                memcpy(queue[head].bytes+16+group.length,grouping==4 ? scratch : pair,bytes);
                group.length+=bytes;
                if (++group.count==(grouping==4 ? 2 : STR_GROUP_MAX)) finish_group();
                goto packed;
            }
            finish_group();
        }
#endif
        if (codecs&16) stored=str_repack(data,stored,&prediction);
#ifdef STREAM_BITMAP
        /* At least two slots are free after closing any partial group.
         * The USB consumer can only advance towards head, so the slot
         * beyond head is private until this trial completes. Reuse it
         * instead of reserving a second 512-byte scratch area. */
        unsigned lag_bytes=512;
        uint8_t *candidate=queue[(head+1u)%SLOTS].bytes;
        if ((codecs&32) && !source && view.divisor>=8 && prediction==1 && stored>=280)
            lag_bytes=str_period_steps(data,stored,candidate,scratch);
        /* The plain FPGA and MCU stress patterns must stay raw even
         * when the receiver understands the optional lag predictor. */
        if ((codecs&128) && view.divisor>=4 && prediction==1)
            stored=str_delta(data,stored,&prediction,scratch);
        if ((codecs&64) && stored<STREAM_N)
            stored=str_sparse(data,stored,&prediction,scratch);
        else if ((codecs&32) && stored==STREAM_N && (source==0 || source==6)) {
            stored=str_period(data,scratch);
            if (stored<STREAM_N) prediction=7;
        }
        if (lag_bytes<stored) {
            memcpy(data,candidate,lag_bytes);
            stored=lag_bytes;
            prediction=7;
        }
#endif
        uint8_t status=flags | (source ? 4 : 0) | (prediction<<4);
        unsigned len=(codecs&4)
            ? str_compact(f,view.session,next_sample,status,stored)
            : str_frame(f,view.session,next_sample,sequence++,status,version,stored);
        submit(len);
#ifdef STREAM_BITMAP
packed:
#endif
        dt=cycles()-begin;
        if (dt>perf.pack_max) perf.pack_max=dt;
        if (SLOTS-free_slots>perf.peak) perf.peak=SLOTS-free_slots;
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
#ifdef STREAM_BITMAP
        view.mode=STR_RESTORING;
        if (!stream_hw_image(false)) {
            view.mode=STR_IMAGE_ERROR;
            view.faults++;
            leave=false;
            return;
        }
        queue=NULL;
        shared_mem_release_stream();
#endif
        selected = false;
        return;
    }
#ifdef STREAM_BITMAP
    if (view.mode==STR_LOADING) {
        bool loaded=stream_hw_image(true);
        queue=(frame_t *)shared_mem_acquire(SHMEM_OWNER_STREAM);
        view.mode=(loaded && queue)?STR_WAIT:STR_IMAGE_ERROR;
        if (view.mode==STR_IMAGE_ERROR) view.faults++;
        if (leave) return;
    }
#endif
    /* Read the clock after the ISR timestamp. An interrupt between two
     * independent reads must not turn a future tick into a wrapped timeout. */
    TickType_t tx_tick = last_tx;
    if (!online || (head != tail && (TickType_t)(xTaskGetTickCount() - tx_tick) > 500)) {
        if (view.mode == STR_LIVE)
            view.faults++;
        if (view.mode!=STR_IMAGE_ERROR) stop(STR_WAIT);
        flush_queue();
        posted = false;
        if (online)
            stream_usb_stalled();
        vTaskDelay(2);
        return;
    }
    if (posted && room()) {
        finish_group();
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
        } else if (source==2 || source==3) {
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
