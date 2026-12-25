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

/* Compare the packed history with a straightforward window over full
 * counts, including both orientations of a one-count transition. */
static void check_average(void)
{
    edge_counter_t test={0};
    uint32_t history[EDGE_AVG_GATES], n=0, seed=13;
    for (unsigned i=0;i<100000;i++) {
        seed=1664525u*seed+1013904223u;
        uint32_t base=(i/1000u)%3==0 ? 0u : (i/1000u)%3==1 ? 41u : 2621440u;
        uint32_t edges=base+(i%200<50 ? 0 : i%200<100 ? 1 : seed>>31);
        if (i%405==1) edges=base+2u<=2621441u ? base+2u : base-1u;
        for (unsigned j=0;j<n;j++)
            if (edges>history[j]+1u || edges+1u<history[j]) n=0;
        if (n==EDGE_AVG_GATES) {
            for (unsigned j=1;j<n;j++) history[j-1]=history[j];
            n--;
        }
        history[n++]=edges;
        uint32_t sum=0;
        for (unsigned j=0;j<n;j++) sum+=history[j];
        test.reading.valid=true;
        edge_average_push(&test,edges);
        assert(test.reading.gates==n && test.reading.sum==sum);
        uint64_t ticks=(uint64_t)n<<20;
        assert(edge_average_hz(&test.reading)==(sum*25000000ull+ticks/2)/ticks);
    }
}

int main(void)
{
    check_average();
    gate(254,0xff0000,UINT32_MAX-60);
    gate(255,0xfffff0,UINT32_MAX-18);
    assert(!c.reading.valid);
    gate(128,0x10,23);
    assert(c.reading.valid && c.reading.edges==32 && c.reading.gates==1);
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
    assert(c.reading.gates==0 && edge_average_hz(&c.reading)==0);
    gate(142,0x100,5986);
    gate(143,0x100,6028);
    for (unsigned i=1;i<=24;i++) gate(143+i,0x100+i*2+i/12,6028+i*42);
    assert(c.reading.gates==24 && c.reading.sum==50 && edge_average_hz(&c.reading)==50);
    gate(168,0x100+50+42,7078);
    assert(c.reading.gates==1 && edge_average_hz(&c.reading)==1001);
    gate(170,0x100+50+42*3,7162);
    assert(!c.reading.valid && !c.reading.gates);
    diag[30]=0;
    gate(142,0x110,5986);
    assert(!c.seen);
    assert(edge_counter_hz(1048576)==25000000);
    assert(edge_counter_hz(1)==24);
    puts("PASS CH1 counter");
}
