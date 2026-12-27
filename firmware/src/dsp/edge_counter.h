/* Rising crossings per 2^20 ticks of the 25 MHz FPGA oscillator. */
#ifndef EDGE_COUNTER_H
#define EDGE_COUNTER_H
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint32_t edges, tick;
    uint8_t level, seq;
    bool valid;
    uint8_t gates;
    uint32_t sum;
} edge_reading_t;

typedef struct {
    edge_reading_t reading;
    uint32_t total, key, since;
    uint32_t base, high;
    uint8_t stamp;
    bool seen, primed;
} edge_counter_t;

static inline uint32_t edge_counter_hz(uint32_t edges)
{
    return (uint32_t)(((uint64_t)edges * 25000000u + (1u<<19)) >> 20);
}

/* A fixed frequency produces either K or K+1 edges per gate. Store one
 * bit per gate and restart when the spread exceeds one. A full history
 * spans 1.00663296 s. Raw readings always describe the latest gate. */
#define EDGE_AVG_GATES 24u

static inline uint32_t edge_average_hz(const edge_reading_t *r)
{
    if (!r->valid || !r->gates) return 0;
    /* Round once after accumulating. Shift first to keep the division
     * 32-bit even at the maximum possible rising edge rate. */
    uint64_t scaled=(uint64_t)r->sum * 25000000u + ((uint32_t)r->gates<<19);
    return (uint32_t)(scaled>>20)/r->gates;
}

static inline void edge_average_push(edge_counter_t *c, uint32_t edges)
{
    edge_reading_t *r=&c->reading;
    if (!r->gates || edges>c->base+1 || edges+1<c->base ||
        (edges<c->base && c->high)) {
        c->base=edges;
        c->high=0;
        r->gates=0;
    } else if (edges<c->base) {
        /* Previous samples were all identical. Rebase by one count. */
        c->base=edges;
        c->high=(1u<<r->gates)-1;
    }
    if (r->gates<EDGE_AVG_GATES) r->gates++;
    uint32_t mask=(1u<<r->gates)-1;
    c->high=((c->high<<1) | (edges-c->base)) & mask;
    if (c->high==mask) {
        c->base++;
        c->high=0;
    }
    r->sum=c->base*r->gates + __builtin_popcount(c->high);
}

/* Both guard bytes must agree. Each read spans several microseconds so
 * even the first byte of a new window precedes the total by >16 ns. */
static inline void edge_counter_push(edge_counter_t *c, const uint8_t d[32],
                                     uint32_t key, uint32_t now)
{
    if (d[30]!=0xc1 || !(d[29]&8) || !(d[13]&0x80)) {
        *c=(edge_counter_t){0};
        return;
    }
    if (d[20]!=d[31]) return;
    const uint8_t stamp=d[20], seq=stamp&127;
    const uint32_t total=((uint32_t)d[21]<<16) | ((uint32_t)d[22]<<8) | d[23];
    const bool reset=!c->seen || key!=c->key || now-c->since>90 ||
                     c->reading.level!=d[27];
    if (!reset && stamp==c->stamp) return;

    /* After changing the front end the first gate may straddle the
     * change. Wait for one boundary, then measure the next whole gate. */
    const bool adjacent=!reset && seq==((c->stamp+1u)&127);
    const uint32_t delta=(total-c->total)&0xffffffu;
    const bool valid=adjacent && c->primed && (stamp&128) && delta<=2621441u;
    if (valid) edge_average_push(c,delta);
    else c->reading=(edge_reading_t){0};
    c->reading.edges=valid?delta:0;
    c->reading.tick=now;
    c->reading.level=d[27];
    c->reading.seq=seq;
    c->reading.valid=valid;
    c->primed=adjacent;
    c->seen=true;
    c->stamp=stamp;
    c->total=total;
    c->since=now;
    c->key=key;
}
#endif
