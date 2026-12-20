#pragma once

#include <stdbool.h>
#include <stdint.h>

/* W25Q absolute byte addresses. Each 1 MiB slot includes its manifest
 * sector. The end of B is the first byte of the user calibration area.
 * The loader, region layer and raw SPI driver must agree on this layout. */
enum {
    FWL_SLOT_SPAN = 0x00100000u,
    FWL_SLOT_A    = 0x00D00000u,
    FWL_SLOT_B    = FWL_SLOT_A + FWL_SLOT_SPAN,
};

static inline bool fw_slot_contains(uint32_t addr, uint32_t len)
{
    /* Check the whole request before splitting it into pages or sectors.
     * Subtraction avoids wraparound at UINT32_MAX and a write cannot
     * continue from slot A into the manifest of B. */
    if (!len || addr < FWL_SLOT_A || addr >= FWL_SLOT_B + FWL_SLOT_SPAN)
        return false;
    uint32_t end = addr < FWL_SLOT_B ? FWL_SLOT_B : FWL_SLOT_B + FWL_SLOT_SPAN;
    return len <= end - addr;
}
