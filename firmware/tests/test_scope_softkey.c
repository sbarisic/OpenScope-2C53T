/* Validate real bar labels and opener dispatch. The simulator tests the
 * actions, channel routing and nested menus with the production tasks. */
#include "instrument_menu.h"
#include "scope_softkey.h"
#include "scope_state.h"
#include "scope_mask.h"
#include "scope_strip.h"
#include "ui.h"
#include "font.h"
#include "theme.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ── the firmware globals this module reads ────────────────────────── */
volatile scope_view_t scope_view = SCOPE_VIEW_TIME;
volatile uint8_t      active_channel = 0;
volatile bool         scope_trig_level_focus, scope_hpos_focus, scope_mask_focus;

/* ── LCD stubs (softkey.c and font.c draw; nothing is checked here) ── */
void lcd_set_pixel(uint16_t x, uint16_t y, uint16_t c) { (void)x; (void)y; (void)c; }
void lcd_set_window(uint16_t x, uint16_t y, uint16_t w, uint16_t h) { (void)x; (void)y; (void)w; (void)h; }
void lcd_write_data(uint16_t d) { (void)d; }
void lcd_blit_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint16_t *p) { (void)x; (void)y; (void)w; (void)h; (void)p; }
void lcd_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }

/* ── the mask, as the module sees it ─────────────────────────────── */
static mask_pf_state_t g_mask = MASK_PF_EMPTY;
static bool g_stop;
mask_pf_state_t scope_mask_state(void) { return g_mask; }
void scope_mask_summary(scope_mask_summary_t *m) { memset(m, 0, sizeof *m); m->state = g_mask; m->stop_on_fail = g_stop; }

static fft_config_t g_fft;
const fft_config_t *fft_get_config(void) { return &g_fft; }

/* ── action stubs: each counts, and mutates what the real one mutates ── */
static unsigned actions;
static menu_id_t opened;
#ifdef CH1_STREAM
unsigned scope_trigger_value(char *out, unsigned n)
{
    snprintf(out,n,"-999.9mV");
    return 1;
}
#endif
void menu_open(menu_id_t id) { actions++; opened=id; }

#define CELL_TEXT_W  (SOFTKEY_CELL_W - 1 - 4)       /* cell, minus divider and left padding */

static void check_fits(const softkey_bar_t *bar, const char *where)
{
    for (int i = 0; i < SOFTKEY_N; i++) {
        const softkey_t *k = &bar->key[i];
        if (!k->label) continue;
        uint16_t lw = font_string_width(k->label, &font_small);
        CHECK(lw <= CELL_TEXT_W, "%s: label '%s' is %u px, cell holds %d", where, k->label, lw, CELL_TEXT_W);
        if (k->value) {
            char v[SOFTKEY_VALUE_MAX];
            v[0] = '\0';
            k->value(v, sizeof v);
            uint16_t vw = font_string_width(v, &font_medium);
            CHECK(vw <= CELL_TEXT_W, "%s: '%s' value '%s' is %u px, cell holds %d", where, k->label, v, vw, CELL_TEXT_W);
            CHECK(strlen(v) + 1 < SOFTKEY_VALUE_MAX, "%s: '%s' value '%s' was truncated", where, k->label, v);
        }
    }
}

/* Detector for check 2, so the negative control can run it too. */
static bool press_does_something(const softkey_bar_t *bar, int slot)
{
    unsigned a0 = actions;
    bool pressed = softkey_bar_press(bar, (int8_t)slot);
    return pressed && actions != a0;
}

static void reset_world(void)
{
    scope_state_init(scope_state_get());
    scope_view = SCOPE_VIEW_TIME;
    active_channel = 0;
    scope_trig_level_focus = scope_hpos_focus = scope_mask_focus = false;
    g_mask = MASK_PF_EMPTY;
    g_stop = false;
    memset(&g_fft, 0, sizeof g_fft);
    opened=IM_CLOSED;
}

/* Visit a state, run the per-bar checks on whatever bar it shows. */
static void visit(const char *where)
{
    const softkey_bar_t *bar = scope_softkey_bar();
    CHECK(softkey_bar_valid(bar), "%s: softkey_bar_valid() rejects the bar", where);
    check_fits(bar, where);
}

int main(void)
{
    /* 1 + 4: every bar, valid and fitting, in the widest states we can make. */
    const softkey_bar_t *const *all = scope_softkey_all_bars();
    int nbars = 0;
    for (; all[nbars]; nbars++) {
        char where[24];
        snprintf(where, sizeof where, "bar %d", nbars);
        CHECK(softkey_bar_valid(all[nbars]), "%s: softkey_bar_valid() rejects it", where);
        for (int mode = 0; mode < TRIG_COUNT; mode++) {
            reset_world();
            scope_state_get()->trigger.mode = (trigger_mode_t)mode;
            for (int cm = 0; cm < CURSOR_MODE_COUNT; cm++) {
                scope_state_get()->cursor.mode = (cursor_mode_t)cm;
                for (int ms = 0; ms < 4; ms++) {
                    g_mask = ms == 0 ? MASK_PF_EMPTY : ms == 1 ? MASK_PF_TEACHING : MASK_PF_READY;
                    g_stop = (ms == 3);
                    for (int v = 0; v < SCOPE_VIEW_COUNT; v++) {
                        scope_view = (scope_view_t)v;
                        g_fft.window = (fft_window_t)(v % FFT_WINDOW_COUNT);
                        for (int p = 0; p < SCOPE_STRIP_PRESET_COUNT; p++) {
                            scope_strip_preset_set((uint8_t)p);
                            for (int src = 0; src < TRIG_SRC_COUNT; src++) {
                                scope_state_get()->trigger.source = (trigger_source_t)src;
                                scope_state_get()->trigger.edge = (trigger_edge_t)(src & 1);
                                check_fits(all[nbars], where);
                            }
                        }
                    }
                }
            }
        }
    }
    CHECK(nbars >= 3, "missing scope bars");
    for (int v=0; v<SCOPE_VIEW_COUNT; ++v) {
        reset_world();
        scope_view=v;
        visit("root");
        const menu_id_t expected[]={
            v==SCOPE_VIEW_TIME?IM_ARROWS:IM_CLOSED,
            v==SCOPE_VIEW_TIME?IM_MEASURE:v==SCOPE_VIEW_XY?IM_CLOSED:IM_WINDOW,
            IM_TRIGGER, IM_VIEW
        };
        for (int i=0;i<4;i++) {
            opened=IM_CLOSED;
            CHECK(scope_softkey_press(i)==(expected[i]!=IM_CLOSED), "view %d slot %d",v,i);
            CHECK(opened==expected[i],"wrong menu on view %d slot %d",v,i);
        }
    }

    /* Negative controls: the checks must be able to fail. */
    {
        softkey_bar_t bad = {{ { "Label", NULL, NULL, NULL }, { NULL, NULL, NULL, NULL },
                               { NULL, NULL, NULL, NULL }, { NULL, NULL, NULL, NULL } }};
        CHECK(!softkey_bar_valid(&bad), "negative control: a label with no handler passed");
        reset_world();
        softkey_bar_t none = {{ { NULL, NULL, NULL, NULL }, { NULL, NULL, NULL, NULL },
                                { NULL, NULL, NULL, NULL }, { NULL, NULL, NULL, NULL } }};
        softkey_bar_t acts = *all[0];
        CHECK(!press_does_something(&none, 0), "negative control: an empty slot 'did something'");
        CHECK(press_does_something(&acts, 0), "control: a key that runs an action was not detected");
    }

    printf("test_scope_softkey: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
