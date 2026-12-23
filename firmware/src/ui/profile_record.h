#pragma once
#include <stdint.h>
#include <stdbool.h>

/* The original four startup words keep their exact offsets. Performance
 * is represented by an erased tail, so selecting it also restores the
 * v1 writer's compatibility before a downgrade. Never claim an unknown
 * tail as ours, even after an interrupted save. */
#define QUALITY_V1 0x31514c44u
static inline bool profile_quality(const volatile uint32_t *p)
{
    return p[4]==QUALITY_V1 && p[5]==~QUALITY_V1;
}
static inline bool profile_writable(const volatile uint32_t *p,unsigned words)
{
    if (p[4]!=UINT32_MAX && p[4]!=QUALITY_V1) return false;
    if (p[5]!=UINT32_MAX && !profile_quality(p)) return false;
    for (unsigned i=6;i<words;i++) if (p[i]!=UINT32_MAX) return false;
    return true;
}
