#pragma once
#include "power.h"
#include <stdbool.h>
#include <stdint.h>

enum { IMAGE_NORMAL, IMAGE_USB, IMAGE_RETURN };
#define IMAGE_TAG 0x53504c40u

static inline bool image_software_reset(uint32_t flags)
{
    /* NRST can accompany the SW indication. POR and watchdog flags
     * disqualify even a retained pair with a valid complement. */
    return (flags & (POWER_RSTF_SW | POWER_RSTF_POR | POWER_RSTF_WDT |
                     POWER_RSTF_WWDT | POWER_RSTF_LP)) == POWER_RSTF_SW;
}

static inline unsigned image_consume(volatile uint32_t req[2], bool software)
{
    uint32_t tag=req[0], inverse=req[1];
    req[0]=req[1]=0;
    if (!software || tag!=~inverse) return IMAGE_NORMAL;
    return (tag==IMAGE_TAG+IMAGE_USB || tag==IMAGE_TAG+IMAGE_RETURN)
           ? tag-IMAGE_TAG : IMAGE_NORMAL;
}

static inline void image_post(volatile uint32_t req[2], bool stream)
{
    uint32_t tag=IMAGE_TAG+(stream ? IMAGE_USB : IMAGE_RETURN);
    req[1]=~tag;
    req[0]=tag;
}
