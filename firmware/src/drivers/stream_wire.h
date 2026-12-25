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
    /* IEEE reflected, including short tails. Keep the table in flash.
     * The AT32 CRC block takes MSB-first words. Reverse the entire
     * little-endian word and the result, not just the byte order. */
    uint32_t c = ~0u;
#ifdef STREAM_HW_CRC
    if (n >= 4) {
        CRC->ctrl = 1;
        do {
            uint32_t w;
            __builtin_memcpy(&w,p,4);
            CRC->dt = __RBIT(w);
            p += 4;
            n -= 4;
        } while (n >= 4);
        c = __RBIT(CRC->dt);
    }
#endif
#define BITSTEP(v) (((v)>>1) ^ (((v)&1u)*0xedb88320u))
#define PAIR(v) BITSTEP(BITSTEP(v))
#define NIB(v) PAIR(PAIR(v))
#define ROW(a) NIB(a),NIB(a+1u),NIB(a+2u),NIB(a+3u)
    static const uint32_t t[16]={ROW(0u),ROW(4u),ROW(8u),ROW(12u)};
#undef ROW
#undef NIB
#undef PAIR
#undef BITSTEP
    while (n--) {
        c ^= *p++;
        c=(c>>4)^t[c&15];
        c=(c>>4)^t[c&15];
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
/* Samples are already in f+28. Source positions refer to the negotiated source
 * timeline, never to USB completion or audio playback time. */
static inline unsigned str_frame(uint8_t *f, uint32_t id, uint64_t first, uint32_t seq, uint8_t flags, unsigned version, unsigned stored)
{
    uint8_t *p = f + 4;
    p[0] = version;
    p[1] = flags | (stored < STREAM_N ? 8u : 0u);
    str_put(p + 2, STREAM_N, 2);
    str_put(p + 4, id, 4);
    str_put(p + 8, first, 8);
    str_put(p + 16, seq, 4);
    str_put(p + 20, id, 4);
    str_put(p + 24 + stored, str_crc(p, 24 + stored), 4);
    return str_wrap(f, STR_DATA, 28 + stored);
}
