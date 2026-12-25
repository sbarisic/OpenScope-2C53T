#ifndef ACQUIRE_RATE_H
#define ACQUIRE_RATE_H
#include "fpga.h"
#include "scope_state.h"

/* Peak skips the fast 5 MS/s engine even though 12.5 MS/s supports it. */
static inline bool acquire_allowed(fpga_acquire_t mode, unsigned code)
{
    if (code >= TIMEBASE_COUNT) return false;
    switch (mode) {
    case FPGA_ACQ_PLAIN: return true;
    case FPGA_ACQ_PEAK: return code == 7 || code >= 9;
    case FPGA_ACQ_AVERAGE: return code >= 11;
    default: return false;
    }
}

static inline uint8_t acquire_target(fpga_acquire_t mode, uint8_t code)
{
    if (acquire_allowed(mode,code)) return code;
    for (unsigned i=0; i<TIMEBASE_COUNT; ++i)
        if (acquire_allowed(mode,i)) return i;
    return code;
}

static inline uint8_t acquire_step(fpga_acquire_t mode, uint8_t code, int dir)
{
    if (dir != -1 && dir != 1) return code;
    for (int i=code+dir; i>=0 && i<TIMEBASE_COUNT; i+=dir)
        if (acquire_allowed(mode,i)) return i;
    return code;
}
#endif
