#pragma once
#include <stdbool.h>
#include <stdint.h>

/* IDs are part of the guard status protocol. Times are wrapping ms. */
enum guard_phase { GI_IDLE, GI_DC, GI_AC, GI_CONFIRM, GI_BLOCK, GI_RETRY,
                   GI_APPLY, GI_RECOVER, GI_FAULT };
enum guard_reason { GR_OK, GR_HIGH, GR_OVERLOAD, GR_INVALID, GR_STALE,
                    GR_LOSS, GR_TIMEOUT, GR_CANCEL, GR_UNTESTED, GR_ROUTE, GR_ENABLED, GR_DISABLED };
enum { GI_DEFAULT=100, GI_STEP=10, GI_MIN=10, GI_MAX=100, GI_NONE=255,
       GI_SAMPLE_MS=600, GI_STAGE_MS=5500, GI_PAIR_MS=3500,
       GI_PROMPT_MS=30000, GI_LOW_COUNT=3 };
typedef struct { uint16_t dc, ac; } guard_limits_t;
typedef struct {
    uint32_t tick;
    int32_t uv;
    uint8_t mode, reason;
} guard_sample_t;
typedef struct {
    guard_limits_t limit;
    uint32_t epoch, since, first_at, last, request;
    int32_t uv;
    uint8_t phase, reason, target, route, lows, measured;
    bool confirmed, valid, remote, qualified, ac_first, unchecked;
} guard_t;
static inline bool gi_limits_ok(guard_limits_t l) {
    return l.dc>=GI_MIN && l.dc<=GI_MAX && l.ac>=GI_MIN && l.ac<=GI_MAX &&
           !(l.dc%GI_STEP) && !(l.ac%GI_STEP);
}
static inline uint8_t gi_restore(uint8_t m) {return m==1 ? 1 : 0;}
static inline bool gi_needs_ok(uint8_t m) {return (m>=2 && m<=5) || m==9;}
/* This is evaluated only on real scanner events. A fresh edge is
 * required even if OK is still down when the prompt becomes visible. */
static inline bool gi_ok_edge(uint32_t when,uint32_t since,uint16_t prior,
                              uint16_t held,uint16_t press,uint16_t ok,bool blocked)
{
    return !blocked && !prior && held==ok && press==ok && (int32_t)(when-since)>0;
}
void gi_direct(guard_t *g,uint8_t target,uint32_t now);
void gi_begin(guard_t *g,uint8_t target,guard_limits_t l,bool qualified, bool ac_first,
              uint32_t now,const guard_sample_t *live);
/* Blanks are never evidence. Only a fresh initial AC blank can wait. */
bool gi_wait_blank(guard_t *g,uint32_t received,uint32_t now);
void gi_report(guard_t *g,guard_sample_t s,uint32_t now);
void gi_tick(guard_t *g,uint32_t now);
void gi_key(guard_t *g,bool physical_ok,uint32_t now);
void gi_cancel(guard_t *g,uint8_t reason,uint32_t now);
bool gi_authorized(const guard_t *g,uint32_t epoch,uint8_t mode,uint32_t now);
void gi_applied(guard_t *g,bool ok,uint32_t now);

#ifdef CH1_STREAM
extern guard_limits_t guard_limits;
extern bool guard_enabled, guard_config_fault;
void guard_policy(bool enabled);
guard_t guard_view(void);
bool guard_active(void);
bool guard_request(uint8_t m,uint32_t usb_id);
void guard_service(void);
void guard_ok(uint32_t epoch);
void guard_cancel(bool open_picker);
void meter_browse(void);
void guard_leave(void);
void guard_rx(uint16_t sequence,uint8_t mode,const volatile uint8_t *frame,uint32_t received);
void guard_usb(const uint8_t *p,unsigned n);
void guard_commit(uint8_t mode);
void guard_draw(void);
uint32_t guard_epoch(void);
bool guard_allows(uint32_t epoch,uint8_t m);
bool guard_remote_busy(void);
bool guard_client(uint32_t request);
#else
static inline bool guard_active(void) {return false;}
#endif
