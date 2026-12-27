/* FNIRSI 2C53T V1.2.0 scope position endpoints. Read-only, no HAL. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t code;         /* DAC1 DHR12R1 or TMR13 C1DT */
    uint16_t raw_q8;       /* estimated ADC zero BEFORE MCU record offset */
} scope_zero_t;

static inline unsigned scope_zero_bank(uint8_t rate, uint8_t mask)
{
    /* Stock SPI 01 code and input mode. Reuse this selection on cap3;
     * physical accuracy at the fast rates still needs a bench check. */
    return rate >= 5 ? 0 : (rate == 4 || mask == 3) ? 1 : 2;
}

static inline uint16_t scope_zero_word(const volatile uint8_t *page, unsigned off)
{
    return (uint16_t)(page[off] | ((uint16_t)page[off + 1] << 8));
}

static inline bool scope_zero_valid(const volatile uint8_t *page)
{
    /* V1.2.0 restore accepts 55/AA, then checks the final CH2 upper
     * halfword at 0x126. Check every pair, including that sentinel.
     * Additional local guardrails, not manufacturer limits: healthy dumps
     * had spans 1487..1653 and midpoints 2359..2535. No known page CRC.
     * Stop before the alternating and gain trims at 0x128 and 0x12c. */
    if (!page || (page[0] != 0x55 && page[0] != 0xaa)) return false;
    for (unsigned i = 0; i < 60; ++i) {
        int lo = scope_zero_word(page, 0x38 + 2*i);
        int hi = scope_zero_word(page, 0xb0 + 2*i);
        int mid = (lo + hi) / 2;
        if (lo == 0 || hi > 4095 || hi-lo < 1200 || hi-lo > 2000 ||
            mid < 1800 || mid > 3100) return false;
    }
    return true;
}

/* Requires a validated page. Stock writers 080089FC and 08008C16
 * interpolate between positions -100 and +100. At position 0 use the
 * truncated midpoint. The adjustment loop at 08023018/74 targets raw
 * codes 28 and 228. Invert that line at the actual integer setting,
 * rounding to 1/256 count. This estimates zero, never the input gain. */
static inline scope_zero_t scope_zero_lookup(const volatile uint8_t *page,
                                            uint8_t rate, uint8_t mask,
                                            uint8_t range, uint8_t ch)
{
    if (ch > 1 || range >= 10 || mask < 1 || mask > 3)
        return (scope_zero_t){0};
    unsigned off = 4*(10*scope_zero_bank(rate, mask) + range) + 2*ch;
    unsigned lo = scope_zero_word(page, 0x38 + off);
    unsigned hi = scope_zero_word(page, 0xb0 + off);
    unsigned code = (lo + hi) / 2, span = hi - lo;
    unsigned raw = 28*256 + ((code-lo)*200*256 + span/2)/span;
    return (scope_zero_t){(uint16_t)code, (uint16_t)raw};
}
