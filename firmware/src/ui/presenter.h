/* Display clock, data-independent region and history state. No LCD or RTOS dependency. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

enum { PANEL_HZ=60, PRESENT_PERIOD=4000000, DISPLAY_W=320, TRACE_H=216 };
enum { TRACE_NORMAL, TRACE_PERSIST, TRACE_ENVELOPE };
typedef struct {
    uint32_t next, period, start, last, probe_ticks, seen, probe_lines, guard, probe_period;
    uint32_t samples[8], jitter;
    uint16_t line, lines;
    uint8_t good, divisor, misses, window;
    bool initialized, locked, have_line, suspect;
} present_clock_t;
typedef struct {
    uint32_t slots, skipped, late, frames, pixels, windows, lost_sync;
    uint32_t frame_cycles, worst, hist[12], dma, faults, busy_cycles;
    uint32_t polls, fresh, commits, rejected, forced, combined, retries, expired;
    uint32_t presented, last_source, snapshot_cycles, history_cycles, history_max;
    uint32_t input_max, stack_words, transfer_max, scan_fails, releases;
    uint32_t analyses,extra,reused,missed_records,extra_skip,rows,gaps,unknown;
    uint32_t merge_max,math_max,plot_max,water_max,extra_late,eligible;
    uint32_t wf_banks,wf_lost,wf_windows,wf_resets;
    uint32_t paired_frames,timing_rate,timing_hz,spectrum_rate,spectrum_hz;
    uint32_t fft_stage[5],idle,complete,scan_ignored;
    uint16_t raw_scan;
    uint8_t madctl, colmod, fail_reason;
} present_stats_t;

typedef struct {
    uint16_t x, y, w, h;
} present_rect_t;
typedef struct {
    uint32_t view;
    uint16_t selected, first;
    bool valid;
} present_view_t;

void present_init(present_clock_t *c,uint32_t now);
bool present_step(present_clock_t *c, uint32_t now, uint32_t *skips);
void present_feedback(present_clock_t *c,uint32_t cost,bool quality);
bool present_scan(present_clock_t *c,uint32_t now,uint16_t line);
bool present_observe(present_clock_t *c,uint32_t now,uint16_t line,bool delayed);
/* Old and new endpoints are inclusive. Output intervals, including
 * the optional clean gap in a dual-channel column, are half open.
 * Keep short gaps in one transfer to amortize LCD address setup. */
typedef struct {
    unsigned first, end, gap_first, gap_end;
} present_damage_t;

static inline present_damage_t present_damage(const uint8_t old[4],
                                              const uint8_t cur[4],
                                              bool ch1,bool ch2)
{
    present_damage_t area={256,0,0,0};
    for (unsigned i=0;i<4;i+=2) {
        if (!(i ? ch2 : ch1)) continue;
        if (old[i]==cur[i] && old[i+1]==cur[i+1]) continue;
        unsigned lo=old[i]<cur[i] ? old[i] : cur[i];
        unsigned hi=old[i+1]>cur[i+1] ? old[i+1] : cur[i+1];
        if (area.end && lo>=area.end+16) {
            area.gap_first=area.end;
            area.gap_end=lo;
        }
        if (lo<area.first) area.first=lo;
        if (hi+1>area.end) area.end=hi+1;
    }
    return area;
}

/* A menu-like view supplies its page identity, list offset and selection.
 * Change the identity after any non-row damage, theme change or takeover. */
uint32_t present_rows(present_view_t *view,uint32_t key,unsigned first,unsigned selected);
bool present_clip(present_rect_t *r,uint16_t bottom);
uint32_t present_bucket(uint32_t cycles);

#define HIT_BYTES (DISPLAY_W * TRACE_H / 4u)
typedef struct {
    uint8_t hits[2][HIT_BYTES];
    uint8_t fade[HIT_BYTES*2];
    /* Each bit covers four rows. Word-align columns for CLZ/RBIT. */
    uint32_t changed[DISPLAY_W][2];
} trace_history_t;
typedef struct {
    uint16_t bound[2][DISPLAY_W][2];
    bool valid;
} envelope_t;
void envelope_add(envelope_t *e,unsigned ch,unsigned x,uint16_t lo,uint16_t hi);
void history_hit(trace_history_t *h,unsigned bank,unsigned ch,unsigned x,unsigned y);
void history_apply(trace_history_t *h,unsigned bank,unsigned fade);
unsigned history_level(const trace_history_t *h,unsigned ch,unsigned x,unsigned y);

#ifdef DISPLAY_PIPELINE
extern present_clock_t display_clock;
extern volatile present_stats_t display_stats;
extern volatile uint8_t display_quality, display_trace;
extern volatile bool display_half,display_detail;
extern volatile bool display_timer_only, display_no_dma, display_pattern, display_force_dma;
extern volatile uint32_t display_input_tick;
enum { SPEC_VIEW, SPEC_WINDOW, SPEC_AUTO, SPEC_UP, SPEC_DOWN, SPEC_IN, SPEC_OUT, SPEC_SPAN };
enum { SPEC_SET_VIEW=16, SPEC_SET_WINDOW=32, SPEC_SET_SPAN=48 };
bool spectrum_request(unsigned op);
void spectrum_service(void);
void spectrum_invalidate(void);
bool spectrum_spare(uint32_t next);
void spectrum_extra(uint32_t next);
extern uint8_t waterfall_seconds;
void display_change_profile(void);
void display_history_capture(void);
void display_history_reset(void);
void display_history_pause(void);
bool display_snapshot(void);
void display_invalidate(void);
void display_takeover(void);
void display_scope_source(uint32_t source);
uint32_t display_capture_id(void);
uint8_t display_timebase(void);
extern volatile bool display_reverse;
void settings_display_invalidate(void);
extern volatile bool display_repaint;
extern volatile bool display_request_reset;
uint32_t display_wait(void);
bool display_due(void);
void display_pattern_draw(void);
void display_tick_end(void);
#endif
