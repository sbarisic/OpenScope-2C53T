#include <assert.h>
#include <stdio.h>
#include "edge_counter.h"

static uint8_t diag[32]={[13]=0x80,[27]=148,[29]=8,[30]=0xc1};
static edge_counter_t c;

static void gate(uint8_t stamp, uint32_t total, uint32_t ms)
{
    diag[20]=diag[31]=stamp;
    diag[21]=total>>16; diag[22]=total>>8; diag[23]=total;
    edge_counter_push(&c,diag,1,ms);
}

int main(void)
{
    gate(254,0xff0000,UINT32_MAX-60);
    gate(255,0xfffff0,UINT32_MAX-18);
    assert(!c.reading.valid);
    gate(128,0x10,23);
    assert(c.reading.valid && c.reading.edges==32);
    gate(128,0x10,38);
    assert(c.reading.tick==23);
    diag[31]++;
    edge_counter_push(&c,diag,1,50);
    assert(c.reading.seq==0 && c.reading.edges==32);
    gate(129,0x10,65);
    assert(c.reading.valid && c.reading.edges==0);
    gate(2,0x30,107);
    assert(!c.reading.valid);
    gate(131,0x40,149);
    assert(c.reading.valid && c.reading.edges==16);
    gate(133,0x80,233);
    assert(!c.reading.valid);
    gate(134,0x90,275);
    assert(!c.reading.valid);
    gate(135,0xa0,317);
    assert(c.reading.valid);
    diag[27]++;
    gate(136,0xb0,359);
    assert(!c.reading.valid);
    gate(137,0xc0,401);
    gate(138,0xd0,443);
    assert(c.reading.valid);
    gate(139,0xe0,5860);
    assert(!c.reading.valid);
    gate(140,0xf0,5902);
    gate(141,0x100,5944);
    assert(c.reading.valid);
    edge_counter_push(&c,diag,2,5955);
    assert(!c.reading.valid);
    diag[30]=0;
    gate(142,0x110,5986);
    assert(!c.seen);
    assert(edge_counter_hz(1048576)==25000000);
    assert(edge_counter_hz(1)==24);
    puts("PASS CH1 counter");
}
