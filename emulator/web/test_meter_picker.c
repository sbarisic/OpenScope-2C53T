/* Exercise the actual key, display and meter tasks, including ticks while
 * the picker is open. Browsing must never request the highlighted mode. */
#include "sim.h"
#include "audio_ui.h"
#include "ui.h"
#include "meter_data.h"
#include "theme.h"
#include "font.h"
#include "softkey.h"

const softkey_bar_t *meter_softkey_bar(uint8_t layout, uint8_t submode);
#include <assert.h>
#include <stdio.h>
#include <string.h>

void sim_boot(void);
void sim_step(int ms);
int sim_key(int id);

static void press(button_id_t b)
{
    int accepted = sim_key(b);
    assert(accepted);
    sim_step(150);
}

static void expect_choice(unsigned m)
{
    assert(meter_picker_active());
    for (unsigned i = 0; i < METER_SUBMODE_COUNT; ++i) {
        uint16_t pixel = sim_panel[45 + i % 6 * 27][7 + i / 6 * 158];
        assert(pixel == (m == i ? theme_get()->highlight : theme_get()->status_bar_bg));
    }
}

static void expect_view(unsigned index)
{
    assert(meter_picker_active());
    for (unsigned i = 0; i < METER_LAYOUT_COUNT; ++i) {
        uint16_t pixel = sim_panel[45 + i % 3 * 55][7 + i / 3 * 158];
        assert(pixel == (index == i ? theme_get()->highlight : theme_get()->status_bar_bg));
    }
}

static void low_limit(char *text)
{
    meter_softkey_bar(METER_LAYOUT_LIMITS, meter_submode)->key[1].value(text, SOFTKEY_VALUE_MAX);
}

int main(void)
{
    sim_boot();
    sim_step(2500);
    press(BTN_MENU);
    press(BTN_DOWN);
    press(BTN_OK);
    sim_step(500);
    assert(current_mode == MODE_MULTIMETER && meter_submode == 0);
    press(BTN_OK);
    assert(meter_hold_is_on());
    press(BTN_MOVE);
    expect_choice(0);
    press(BTN_UP);
    expect_choice(5);
    press(BTN_RIGHT);
    expect_choice(10); /* shorter right column */
    press(BTN_DOWN);
    expect_choice(6);
    press(BTN_LEFT);
    expect_choice(0);
    press(BTN_RIGHT);
    press(BTN_DOWN);
    sim_step(1500);
    expect_choice(7);
    assert(meter_submode == 0 && meter_reading.submode == 0 && meter_hold_is_on());
    press(BTN_MENU);
    assert(current_mode == MODE_MULTIMETER && meter_submode == 0);
    assert(!meter_picker_active() && meter_hold_is_on());
    press(BTN_MOVE);
    press(BTN_OK); /* selecting the same function keeps the held reading */
    assert(!meter_picker_active() && meter_hold_is_on());

    press(BTN_MOVE);
    press(BTN_RIGHT);
    press(BTN_DOWN);
    press(BTN_OK);
    sim_step(400);
    assert(!meter_picker_active() && meter_submode == 7 && !meter_hold_is_on());
    assert(meter_reading.submode == 7 && meter_continuity_fast());
    press(BTN_LEFT);
    expect_choice(6);
    assert(meter_submode == 7);
    press(BTN_OK);
    assert(meter_submode == 6);
    press(BTN_RIGHT);
    expect_choice(7);
    assert(meter_submode == 6);
    press(BTN_OK);
    assert(meter_submode == 7);
    press(BTN_MOVE);
    expect_choice(7);
    press(BTN_MOVE);
    assert(!meter_picker_active() && meter_submode == 7);

    /* Each entry is directly selectable. A live frame must not erase the
     * selection, and both numeric current inputs must fit the cell. */
    for (unsigned m = 0; m < METER_SUBMODE_COUNT; ++m) {
        for (unsigned i=0; meter_submode && i<METER_SUBMODE_COUNT; ++i) {
            press(BTN_RIGHT);
            expect_choice((meter_submode+1)%METER_SUBMODE_COUNT);
            press(BTN_OK);
        }
        assert(!meter_submode);
        press(BTN_MOVE);
        if (m >= 6) press(BTN_RIGHT);
        for (unsigned i = 0; i < m % 6; ++i) press(BTN_DOWN);
        expect_choice(m);
        assert(meter_submode == 0);
        press(BTN_OK);
        assert(meter_submode == m && !meter_picker_active());
    }
    assert(font_string_width("DC mA", &font_medium)+22 <= 150);
    assert(font_string_width("AC mA", &font_medium)+22 <= 150);
    assert(font_string_width("Fuse (DC V only)", &font_medium) <= 141);
    /* Fuse is DC only. AC and resistance can still reach Audio. */
    for (unsigned m = 10; m; --m) {
        assert(meter_submode == m);
        press(BTN_PRM);
        expect_view(0);
        press(BTN_UP);
        expect_view(2);
        press(BTN_RIGHT);
        expect_view(audio_supported(m)?5:3);
        press(BTN_DOWN);
        expect_view(3);
        press(BTN_UP);
        expect_view(audio_supported(m)?5:3);
        press(BTN_PRM);
        assert(!meter_picker_active() && meter_layout == METER_LAYOUT_BIG && meter_submode == m);
        press(BTN_LEFT);
        expect_choice(m-1);
        press(BTN_OK);
    }
    sim_step(500);
    press(BTN_TRIGGER);
    assert(meter_rel_enabled);
    float ref = meter_rel_reference;
    press(BTN_OK);
    assert(meter_hold_is_on());
    press(BTN_PRM);
    unsigned pixels = lcd_stat_px;
    meter_picker_key(BTN_DOWN);
    draw_meter_screen();
    /* Two 150 x 52 cells, allowing overlapping glyph edges. Compare
     * the incremental result with a full repaint of the same menu. */
    unsigned writes = lcd_stat_px - pixels;
    assert(writes >= 2 * 150 * 52 && writes < 16000);
    static uint16_t panel[240][320];
    memcpy(panel, sim_panel, sizeof panel);
    meter_screen_invalidate();
    draw_meter_screen();
    assert(!memcmp(panel, sim_panel, sizeof panel));
    pixels = lcd_stat_px;
    draw_meter_screen();
    assert(lcd_stat_px == pixels);
    expect_view(1);
    uint32_t reports = meter_reading.update_count;
    press(BTN_MOVE);
    press(BTN_SELECT);
    press(BTN_TRIGGER);
    press(BTN_AUTO);
    sim_step(1000);
    expect_view(1);
    assert(meter_reading.update_count > reports && meter_layout == METER_LAYOUT_BIG && !meter_submode);
    press(BTN_MENU);
    assert(!meter_picker_active() && current_mode == MODE_MULTIMETER);
    press(BTN_PRM);
    expect_view(0);
    press(BTN_OK);
    assert(!meter_picker_active() && meter_hold_is_on());
    press(BTN_PRM);
    press(BTN_DOWN);
    press(BTN_OK);
    assert(meter_layout == METER_LAYOUT_CHART && meter_hold_is_on());
    assert(meter_rel_enabled && ref == meter_rel_reference);
    press(BTN_OK);
    press(BTN_TRIGGER);
    assert(!meter_hold_is_on() && !meter_rel_enabled);
    press(BTN_PRM);
    expect_view(1);
    press(BTN_DOWN);
    press(BTN_OK);
    assert(meter_layout == METER_LAYOUT_STATS);

    char before[SOFTKEY_VALUE_MAX], after[SOFTKEY_VALUE_MAX];
    press(BTN_PRM);
    expect_view(2);
    press(BTN_RIGHT);
    expect_view(5);
    press(BTN_OK);
    assert(meter_layout==METER_LAYOUT_AUDIO);
    unsigned old=audio_mode(0)->span;
    press(BTN_SELECT);
    assert(monitor_editing());
    press(BTN_RIGHT);
    press(BTN_MENU);
    assert(!monitor_editing() && audio_mode(0)->span==old);
    press(BTN_SELECT);
    press(BTN_RIGHT);
    press(BTN_OK);
    assert(!monitor_editing() && audio_mode(0)->span==old+1 && !meter_hold_is_on());
    press(BTN_PRM);
    expect_view(5);
    press(BTN_DOWN);
    expect_view(3);
    low_limit(before);
    assert(!strcmp(before, "--"));
    press(BTN_OK);
    assert(meter_layout == METER_LAYOUT_LIMITS);
    low_limit(before);
    assert(strcmp(before, "--"));
    press(BTN_UP);
    low_limit(after);
    assert(strcmp(before, after));
    press(BTN_PRM);
    expect_view(3);
    press(BTN_LEFT);
    press(BTN_OK);
    assert(meter_layout == METER_LAYOUT_BIG);
    press(BTN_PRM);
    press(BTN_RIGHT);
    press(BTN_OK);
    low_limit(before);
    assert(!strcmp(before, after));

    press(BTN_PRM);
    press(BTN_UP);
    expect_view(5);
    press(BTN_UP);
    expect_view(4);
    /* Guard against a stale highlight if DC V ceases to be active. */
    meter_submode = 1;
    assert(meter_picker_needs_refresh());
    sim_step(150);
    assert(!meter_picker_needs_refresh());
    meter_picker_key(BTN_OK);
    assert(meter_submode == 1 && meter_layout == METER_LAYOUT_LIMITS);
    press(BTN_DOWN);
    expect_view(5);
    press(BTN_DOWN);
    expect_view(3);
    meter_submode = 0;
    sim_step(150);
    press(BTN_DOWN);
    expect_view(4);
    press(BTN_OK);
    assert(meter_layout == METER_LAYOUT_FUSE && !meter_submode);
    press(BTN_MOVE);
    assert(!meter_picker_active());
    for (unsigned i = 0; i < FUSE_VIEW_COUNT; ++i) {
        assert(fuse_view == i);
        press(BTN_PRM);
        expect_view(4);
        press(BTN_TRIGGER);
        press(BTN_PRM);
        assert(!meter_picker_active() && fuse_view == i);
        press(BTN_PRM);
        press(BTN_LEFT);
        press(BTN_OK);
        assert(meter_layout == METER_LAYOUT_CHART);
        press(BTN_PRM);
        press(BTN_RIGHT);
        press(BTN_OK);
        assert(meter_layout == METER_LAYOUT_FUSE && fuse_view == i);
        press(BTN_TRIGGER);
    }
    /* Exercise the USB mode command's cancel hook and the display task's
     * independently observed mode exit without a physical MENU press. */
    press(BTN_PRM);
    meter_picker_cancel();
    assert(!meter_picker_active());
    meter_layout = METER_LAYOUT_BIG;
    press(BTN_PRM);
    expect_view(0);
    current_mode = MODE_OSCILLOSCOPE;
    sim_step(300);
    assert(!meter_picker_active());
    puts("Meter pickers: 11 functions, 6 views, HOLD, REL, limits, live updates and Fuse pages passed");
    return 0;
}
