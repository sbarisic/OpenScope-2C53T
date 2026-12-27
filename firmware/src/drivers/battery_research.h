/* Temporary battery characterization log. Keep completed minutes through
 * host reconnects, independently of the shorter runtime regression. */
#pragma once
#include "battery_runtime.h"

enum { BAT_MINUTES=60 };
typedef struct {
    battery_minute_t rows[BAT_MINUTES];
    uint32_t sum;
    uint8_t count, next, seconds, profile;
    bool continuous;
} battery_log_t;
_Static_assert(sizeof(battery_minute_t)==4, "minute storage budget");

static inline void battery_log_step(volatile battery_log_t *log,
                                    const battery_info_t *b, unsigned profile, unsigned periods)
{
    if (!discharge_valid(b,periods) || profile!=log->profile) {
        log->sum=log->seconds=0;
        log->profile=profile;
        log->continuous=false;
        return;
    }
    log->sum+=b->sample;
    if (++log->seconds<60) return;
    log->rows[log->next]=(battery_minute_t){
        .tick=(uint16_t)b->tick, .mv=(log->sum+30)/60,
        .profile=profile, .start=!log->continuous
    };
    log->next=(log->next+1)%BAT_MINUTES;
    if (log->count<BAT_MINUTES) ++log->count;
    log->continuous=true;
    log->seconds=log->sum=0;
}

static inline bool battery_log_read(const volatile battery_log_t *log, unsigned index,
                                    battery_minute_t *point)
{
    if (index>=log->count) return false;
    *point=log->rows[(log->next+BAT_MINUTES-log->count+index)%BAT_MINUTES];
    return true;
}
