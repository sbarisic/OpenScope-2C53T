#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "stream_wire.h"

uint32_t ticks;
static bool connected = true, pending, blocked;
static uint16_t tag;
static unsigned size;
static uint8_t bytes[32768];
static int stalled;
void stream_usb_stalled(void)
{
    stalled++;
}
bool stream_usb_online(void)
{
    return connected;
}
bool stream_usb_push(uint8_t *p, uint16_t n)
{
    if (blocked)
        return false;
    assert(n <= 64 && size + n <= sizeof bytes);
    memcpy(bytes + size, p, n);
    size += n;
    return true;
}
bool stream_hw_start(uint8_t r, uint8_t ac, bool pattern)
{
    assert(ac == 1 && r == 3 && pattern);
    tag = 0;
    return true;
}
void stream_hw_stop(void)
{
    pending = false;
}
bool stream_hw_ready(void)
{
    return pending;
}
bool stream_hw_read(uint16_t *idx, uint8_t *samples)
{
    assert(pending);
    pending = false;
    *idx = tag++;
    for (unsigned i = 0; i < 512; i++)
        samples[i] = (uint8_t)(i ^ *idx ^ (i >> 8));
    return true;
}
static void pump(void)
{
    for (int i = 0; i < 200; i++)
        stream_usb_irq();
}
static void request(uint8_t command, uint8_t *p, unsigned n)
{
    size = 0;
    stream_request(command, p, n);
    stream_poll();
    pump();
}
static void sample(void)
{
    size = 0;
    pending = true;
    stream_poll();
    pump();
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    uint8_t start[] = {123, 0, 0, 0, 3, 1, 1}, caps[] = {1};
    stream_enter();
    request(STR_CAPS, caps, 1);
    assert(size == 17 && bytes[1] == STR_CAPS_R && str_get(bytes + 8) == 250000);
    request(STR_START, start, 7);
    assert(size == 49 && bytes[1] == STR_STATE && bytes[5] == STR_LIVE);
    sample();
    assert(size == 545);
    FILE *fixture = fopen(argv[1], "r");
    assert(fixture);
    for (unsigned i = 0; i < size; i++) {
        unsigned b;
        assert(fscanf(fixture, "%2x", &b) == 1 && bytes[i] == b);
    }
    fclose(fixture);
    request(STR_START, start, 7);
    assert(tag == 1);
    tag = 3;
    sample();
    assert(str_get(bytes + 12) == 1536 && bytes[5] == 5 && stream_view().drops == 1024);
    blocked = true;
    for (int i = 0; i < 20; i++)
        sample();
    assert(stream_view().drops == 4096);
    blocked = false;
    pump();
    sample();
    assert(bytes[5] == 6 && str_get(bytes + 12) == 24 * 512);
    for (unsigned i = 25; i <= 65536; i++) {
        sample();
        assert(size == 545 && str_get(bytes + 12) == i * 512);
    }
    connected = false;
    stream_poll();
    assert(stream_view().mode == STR_WAIT);
    connected = true;
    start[0]++;
    request(STR_START, start, 7);
    ticks += 700;
    stream_poll();
    assert(stream_view().mode == STR_ERROR);
    start[0]++;
    request(STR_START, start, 7);
    request(STR_STOP, start, 4);
    assert(stream_view().mode == STR_WAIT);
    start[0]++;
    start[6] = 3;
    request(STR_START, start, 7);
    ticks += 2;
    size = 0;
    stream_poll();
    pump();
    assert(size == 545 && bytes[1] == STR_DATA);
    blocked = true;
    ticks += 2;
    stream_poll();
    ticks += 501;
    stream_poll();
    assert(stalled == 1 && stream_view().mode == STR_WAIT);
    blocked = false;
    stream_exit();
    stream_poll();
    assert(!stream_active());
    puts("PASS framing, retry, overflow, wrap, timeout, disconnect, stop");
}
