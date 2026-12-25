/*
 * Scope softkeys -- see scope_softkey.h and docs/specs/platform/softkey-ui.md.
 */
#include "scope_softkey.h"
#include "scope_state.h"
#include "scope_mask.h"
#include "ui.h"
#include "instrument_menu.h"
#include <stdio.h>

void scope_softkeys_timeout(void)
{
    scope_trig_level_focus = false;
    scope_hpos_focus = false;
    scope_mask_focus = false;
}

/* What the arrows own right now -- in the order the arrow handlers in
 * input_handler.c test it, so the label cannot claim a control the arrows
 * do not have (cursors first, then the mask, then the level, then position). */
static void skv_arrows(char *b, uint8_t n)
{
    const scope_state_t *ss = scope_state_get();
    const char *t = "V/div";
    if (ss->cursor.mode != CURSOR_OFF)                          t = "Cursors";
    else if (scope_mask_focus && scope_mask_state() != MASK_PF_EMPTY) t = "Mask tol";
    else if (scope_trig_level_focus)                            t = "Trig lvl";
    else if (scope_hpos_focus)                                  t = "Position";
    snprintf(b, n, "%s", t);
}
static bool ska_arrows(void)
{
    char v[SOFTKEY_VALUE_MAX];
    skv_arrows(v, sizeof v);
    return v[0] != 'V';                     /* highlighted while not the default */
}

static void skv_measure(char *b, uint8_t n)
{
    mask_pf_state_t st = scope_mask_state();
    const char *t = (st == MASK_PF_TEACHING) ? "Teach"
                  : (st != MASK_PF_EMPTY)    ? "Mask"
                  : (scope_state_get()->cursor.mode != CURSOR_OFF) ? "Cursor" : "Pick";
    snprintf(b, n, "%s >", t);
}
static bool ska_measure(void)
{
    return scope_mask_state() != MASK_PF_EMPTY ||
           scope_state_get()->cursor.mode != CURSOR_OFF;
}

static void skv_trigger(char *b, uint8_t n)
{
#ifdef CH1_STREAM
    if (scope_trig_level_focus && scope_view == SCOPE_VIEW_TIME) {
        scope_trigger_value(b, n);
        return;
    }
#endif
    snprintf(b, n, "%s >", trigger_mode_labels[scope_state_get()->trigger.mode]);
}

static void skv_view(char *b, uint8_t n)
{
    static const char *const names[SCOPE_VIEW_COUNT] = { "Time", "FFT", "Split", "Waterfall", "X-Y" };
    snprintf(b, n, "%s", (scope_view < SCOPE_VIEW_COUNT) ? names[scope_view] : "?");
}

#ifdef FEATURE_FFT
static void skv_window(char *b, uint8_t n)
{
    static const char *const names[] = { "Rect", "Hann", "Hamm", "BHar", "Flat" };
    const fft_config_t *cfg = fft_get_config();
    unsigned w = cfg ? (unsigned)cfg->window : 0u;
    snprintf(b, n, "%s", (w < sizeof names / sizeof names[0]) ? names[w] : "?");
}
#endif

/* ── presses that only move between menus ───────────────────────── */

static void skp_arrows(void) { menu_open(IM_ARROWS); }
static void skp_measure(void) { menu_open(IM_MEASURE); }
static void skp_trigger(void) { menu_open(IM_TRIGGER); }
#ifdef FEATURE_FFT
static void skp_view(void) { menu_open(IM_VIEW); }
static void skp_window(void) { menu_open(IM_WINDOW); }
#endif

#ifdef FEATURE_FFT
#define VIEW_KEY  { "View", skv_view, skp_view, NULL }
#else
#define VIEW_KEY  { NULL, NULL, NULL, NULL }   /* one view only: no key */
#endif

static const softkey_bar_t bar_main = {{
    { "Arrows",  skv_arrows,  skp_arrows, ska_arrows },
    { "Measure", skv_measure, skp_measure,      ska_measure },
    { "Trigger", skv_trigger, skp_trigger,      NULL },
    VIEW_KEY,
}};

#ifdef FEATURE_FFT
/* FFT, Split and Waterfall: the arrows set reference level and zoom there
 * (input_handler.c), so there is no Arrows key to offer; cursors and the
 * mask are time-view tools. */
#ifdef DISPLAY_PIPELINE
#include "presenter.h"
static void skv_span(char *b,uint8_t n) { snprintf(b,n,"%u s",waterfall_seconds); }
static void skp_span(void) { menu_open(IM_SPAN); }
static const softkey_bar_t bar_waterfall = {{
    { "Span", skv_span, skp_span, NULL },
    { "Window", skv_window, skp_window, NULL },
    { "Trigger", skv_trigger, skp_trigger, NULL },
    VIEW_KEY,
}};
#endif
static const softkey_bar_t bar_fft = {{
    { NULL, NULL, NULL, NULL },
    { "Window",  skv_window,  skp_window, NULL },
    { "Trigger", skv_trigger, skp_trigger,          NULL },
    VIEW_KEY,
}};
#endif

/* X-Y: no time axis, no cursors or mask on it. */
static const softkey_bar_t bar_xy = {{
    { NULL, NULL, NULL, NULL },
    { NULL, NULL, NULL, NULL },
    { "Trigger", skv_trigger, skp_trigger, NULL },
    VIEW_KEY,
}};

const softkey_bar_t *const *scope_softkey_all_bars(void)
{
    static const softkey_bar_t *const all[] = {
        &bar_main,
#ifdef FEATURE_FFT
        &bar_fft,
#ifdef DISPLAY_PIPELINE
        &bar_waterfall,
#endif
#endif
        &bar_xy, NULL
    };
    return all;
}

const softkey_bar_t *scope_softkey_bar(void)
{
    if (scope_view == SCOPE_VIEW_XY) return &bar_xy;
#ifdef FEATURE_FFT
#ifdef DISPLAY_PIPELINE
    if (scope_view==SCOPE_VIEW_WATERFALL) return &bar_waterfall;
#endif
    if (scope_view != SCOPE_VIEW_TIME) return &bar_fft;
#endif
    return &bar_main;
}

bool scope_softkey_press(int8_t slot)
{
    return softkey_bar_press(scope_softkey_bar(), slot);
}

void scope_softkeys_draw(void) { softkey_bar_draw(scope_softkey_bar()); }

uint32_t scope_softkeys_epoch(void)
{
    return softkey_bar_epoch(scope_softkey_bar());
}
