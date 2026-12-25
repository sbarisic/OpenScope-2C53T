#ifdef CH1_STREAM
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
static uint8_t flags, source;
typedef struct {
    uint8_t cmd, n, data[7];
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
    if (!stream_usb_push(f->bytes + offset, n))
        return;
    last_tx = xTaskGetTickCountFromISR();
    offset += n;
    if (offset == f->length) {
        offset = 0;
        tail = (tail + 1) % SLOTS;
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
    if (head == tail)
        last_tx = xTaskGetTickCount();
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
    p[0] = 1;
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
    submit(str_wrap(f, STR_STATE, 44));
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
        inbox.n = n <= 7 ? n : 0;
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
static void command(request_t r)
{
    uint32_t id = str_get(r.data);
    if (r.cmd == STR_CAPS && r.n == 1 && r.data[0] == 1) {
        uint8_t *f = queue[head].bytes;
        uint8_t cap[] = {1, view.mode, 1, 3, 0x90, 0xd0, 3, 0, 0, 2, 0xff, 3};
        memcpy(f + 4, cap, sizeof cap);
        submit(str_wrap(f, STR_CAPS_R, sizeof cap));
        return;
    }
    if (!id) {
        nak(13);
        return;
    }
    if (r.cmd == STR_START && (r.n == 6 || r.n == 7)) {
        uint8_t src = r.data[6]; /* 0 ADC, 1 FPGA, 2 MCU, 3 MCU +20% */
        if (r.data[4] >= 10 || r.data[5] > 1 || src > 3) {
            nak(13);
            return;
        }
        if (view.mode == STR_LIVE) {
            if (id != view.session || view.range != r.data[4] || view.ac != r.data[5] ||
                src != source) {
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
        source = src;
        view = (stream_view_t){STR_WAIT, r.data[4], r.data[5], id, 0, 0, src};
        flags = sequence = 0;
        next_sample = fpga_lost = host_lost = 0;
        if (src < 2) {
            if (!stream_hw_start(view.range, view.ac, src == 1)) {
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
    bool full = room() < 2;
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
        if (!stream_hw_read(&tag, data)) {
            stop(STR_ERROR);
            state(4);
            return;
        }
        /* The FPGA tag wraps every 134 s. The no-block timeout below
         * ensures the gap is unambiguous. Never bridge a reset silently. */
        uint16_t missing = (uint16_t)(tag - expected);
        if (missing > 512) {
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
    if (full) {
        host_lost += STREAM_N;
        view.drops += STREAM_N;
        flags |= 2;
    } else {
        str_frame(f, view.session, next_sample, sequence++, flags | (source ? 4 : 0));
        submit(STREAM_BYTES);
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
            uint64_t due = (uint64_t)(now - benchmark_start) * (source == 3 ? 300u : 250u);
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
