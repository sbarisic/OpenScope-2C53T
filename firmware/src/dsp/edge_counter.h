/* Rising crossings per 2^20 ticks of the 25 MHz FPGA oscillator. */
#ifndef EDGE_COUNTER_H
#define EDGE_COUNTER_H
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint32_t edges, tick;
    uint8_t level, seq;
    bool valid;
} edge_reading_t;

typedef struct {
    edge_reading_t reading;
    uint32_t total, key, since;
    uint8_t stamp;
    bool seen, primed;
} edge_counter_t;

static inline uint32_t edge_counter_hz(uint32_t edges)
{
    return (uint32_t)(((uint64_t)edges * 25000000u + (1u<<19)) >> 20);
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
    c->reading=(edge_reading_t){valid?delta:0,now,d[27],seq,valid};
    c->primed=adjacent;
    c->seen=true;
    c->stamp=stamp;
    c->total=total;
    c->since=now;
    c->key=key;
}
#endif
