#pragma once
#include <stdint.h>
#include "stream.h"

/* Do not cast an incoming packet to a packed struct. The legacy envelope
 * length is big endian, but the payload is little endian, even on USB. */
static inline void str_put(uint8_t *p, uint64_t v, unsigned n)
{
    while (n--) {
        *p++ = (uint8_t)v;
        v >>= 8;
    }
}
static inline uint32_t str_get(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline uint32_t str_crc(const uint8_t *p, unsigned n)
{
    uint32_t c = ~0u;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++)
            c = (c >> 1) ^ ((0u - (c & 1u)) & 0xedb88320u);
    }
    return ~c;
}
static inline unsigned str_wrap(uint8_t *f, uint8_t cmd, unsigned n)
{
    f[0] = 0xaa;
    f[1] = cmd;
    f[2] = n >> 8;
    f[3] = n;
    uint8_t x = 0;
    for (unsigned i = 1; i < n + 4; i++)
        x ^= f[i];
    f[n + 4] = x;
    return n + 5;
}
/* Samples are already in f+28. Source positions refer to the raw 250 kHz
 * timeline, never to USB completion or audio playback time. */
static inline void str_frame(uint8_t *f, uint32_t id, uint64_t first, uint32_t seq, uint8_t flags)
{
    uint8_t *p = f + 4;
    p[0] = 1;
    p[1] = flags;
    str_put(p + 2, STREAM_N, 2);
    str_put(p + 4, id, 4);
    str_put(p + 8, first, 8);
    str_put(p + 16, seq, 4);
    str_put(p + 20, id, 4);
    str_put(p + 536, str_crc(p, 536), 4);
    str_wrap(f, STR_DATA, 540);
}
