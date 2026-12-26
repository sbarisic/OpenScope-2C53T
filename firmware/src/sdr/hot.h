#pragma once
/* Upper flash has wait states. Copy only the inner loops at startup, using
 * the ordinary .data copy so the vector table and handoff remain unchanged. */
#if defined(RESIDENT) && defined(SDR_GUEST)
#define SDR_HOT __attribute__((section(".sdr_hot"), noinline))
#else
#define SDR_HOT
#endif
