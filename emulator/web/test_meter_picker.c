/* Exercise the actual key, display and meter tasks, including ticks while
 * the picker is open. Browsing must never request the highlighted mode. */
#include "sim.h"
#include "ui.h"
#include "meter_data.h"
#include "theme.h"
#include "font.h"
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

int main(void)
{
    sim_boot();
    sim_step(2500);
    press(BTN_MENU);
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
    assert(meter_submode == 6);
    press(BTN_RIGHT);
    assert(meter_submode == 7);
    press(BTN_MOVE);
    expect_choice(7);
    press(BTN_MOVE);
    assert(!meter_picker_active() && meter_submode == 7);

    /* Each entry is directly selectable. A live frame must not erase the
     * selection, and both numeric current inputs must fit the cell. */
    for (unsigned m = 0; m < METER_SUBMODE_COUNT; ++m) {
        while (meter_submode != 0) press(BTN_RIGHT);
        press(BTN_MOVE);
        if (m >= 6) press(BTN_RIGHT);
        for (unsigned i = 0; i < m % 6; ++i) press(BTN_DOWN);
        expect_choice(m);
        assert(meter_submode == 0);
        press(BTN_OK);
        assert(meter_submode == m && !meter_picker_active());
    }
    assert(font_string_width("DC Current (mA)", &font_medium) <= 141);
    assert(font_string_width("AC Current (mA)", &font_medium) <= 141);
    for (unsigned i = 0; i < 3; ++i) {
        press(BTN_PRM);
        press(BTN_MOVE);
        expect_choice(10);
        press(BTN_MOVE);
        assert(!meter_picker_active() && meter_submode == 10);
    }
    assert(meter_layout == METER_LAYOUT_LIMITS);
    press(BTN_PRM);
    assert(meter_layout == METER_LAYOUT_FUSE);
    press(BTN_MOVE);
    assert(!meter_picker_active() && meter_layout == METER_LAYOUT_FUSE);
    puts("Meter picker: 11 functions, live preview isolation, HOLD, cancel, cycling and Fuse pass");
    return 0;
}
