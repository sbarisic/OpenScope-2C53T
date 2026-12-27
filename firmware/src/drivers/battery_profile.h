#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { BP_NORMAL, BP_ECO, BP_DEEP, BP_COUNT };
enum { BP_DARK_MS=10000, BP_CLIENT_MS=2000 };
static inline unsigned bp_target(unsigned selection, bool busy)
{
    return busy || selection>=BP_COUNT ? BP_NORMAL : selection;
}
static inline unsigned bp_light(unsigned profile, uint32_t now, uint32_t touched)
{
    if (profile==BP_DEEP) return now-touched>=BP_DARK_MS ? 0 : 10;
    return profile==BP_ECO ? 20 : 100;
}
static inline bool bp_recent(uint32_t now, uint32_t last, bool seen)
{
    return seen && now-last<BP_CLIENT_MS;
}

#if defined(AWG) && !defined(EMULATOR_BUILD)
#define BATTERY_PROFILES
/* Only the display task publishes the effective profile. The acquisition
 * task reports the actual park state separately, after each SPI transition. */
extern volatile uint8_t bp_choice, bp_active, bp_parked, bp_duty;
extern volatile uint32_t bp_sleeps, bp_faults;
bool bp_busy(void);
void bp_wave_request(void);
void bp_touch(void);
#endif
