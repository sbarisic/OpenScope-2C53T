#ifndef OPEN_CAN_MONITOR_H
#define OPEN_CAN_MONITOR_H
#include "can_rx.h"

enum { CM_LIVE=256, CM_HISTORY=512, CM_RULES=16, CM_PACKETS=28 };
enum { CM_DISPLAY, CM_CAPTURE };
enum { CM_DIFF, CM_CH1, CM_CH2, CM_SWCAN };
/* GMLAN interpretation is opt-in via the acquisition source. Keep all
 * fields including the reserved bits and retain the original ID. */
typedef struct { uint8_t priority, reserved, source; uint16_t pid; } cm_gm;
static inline bool cm_gm_id(const cr_frame *m, cm_gm *out)
{
    if ((m->flags & (CR_SWCAN|CR_EXT|CR_FD))!=(CR_SWCAN|CR_EXT)) return false;
    unsigned id=m->id;
    *out=(cm_gm){.priority=id>>26,.pid=(id>>13)&0x1fff,
                 .reserved=(id>>8)&31,.source=id&255};
    return true;
}
typedef struct {
    uint32_t value, mask;
    uint8_t extended;
} cm_rule;
typedef struct { cm_rule rule[CM_RULES]; uint8_t n; } cm_filter;
typedef struct {
    cr_frame frame;
    uint64_t changed;
    uint32_t count, interval;
} cm_row;
typedef struct {
    uint8_t source; /* CM_DIFF, CM_CH1, CM_CH2 or CM_SWCAN (CH1) */
    uint8_t invert, rate, data_rate, point, threshold;
} cm_config;
typedef struct {
    cr_rx rx;
    uint16_t strip[320*16];
    cm_filter filter[2];
    cm_row live[CM_LIVE];
    cr_frame history[CM_HISTORY];
    uint16_t hash[CM_LIVE*2];
    uint32_t total, fd, written, untracked, filtered;
    uint16_t rows, retained, head;
    uint8_t packets[CM_PACKETS+1][520];
    uint32_t worst_cycles, high_water, spi_cycles, discarded;
    uint32_t stack_free, heap_free;
    uint8_t selected_change[64];
    uint16_t watched;
    cm_config config;
    uint8_t low, high, range, raw, primed_again, wake_level;
    uint8_t headers[32][8], header_count, bad_run;
    uint32_t rejected, repaired, last_cycle, encoded, packed;
    uint16_t wire_tag;
    bool masked_tag, wire_valid;
} cm_session;

bool cm_parse(cm_rule *, const char *digits);
bool cm_match(const cm_filter *, const cr_frame *);
void cm_store(void *, const cr_frame *);
void cm_start(cm_session *);
void cm_resume(cm_session *);
const cr_frame *cm_back(const cm_session *, unsigned age);
void cm_watch(cm_session *, unsigned row);
#endif
