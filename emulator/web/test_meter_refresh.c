/* Compare incremental Big, Graph and Stats views on the simulated ST7789 with a fresh
 * render. Keep simulated time frozen for the pixel tests, then exercise the
 * display task with two updates between simulated meter frames. */
#include "sim.h"
#include "ui.h"
#include "meter_data.h"
#include "lcd.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

extern bool sim_pc3_tone;
void sim_boot(void);
void sim_step(int ms);

static uint16_t saved[LCD_HEIGHT][LCD_WIDTH];

static unsigned render(const char *text, float value, bool exact)
{
    meter_reading.value = value;
    strcpy(meter_reading.display_str, text);
    ++meter_reading.display_update_count;

    memcpy(saved, sim_panel, sizeof saved);
    unsigned start = lcd_stat_px, wins = lcd_stat_win;
    draw_meter_screen();
    unsigned pixels = lcd_stat_px - start;
    if (exact) {
        unsigned changed = 0;
        for (unsigned y = 0; y < LCD_HEIGHT; ++y)
            for (unsigned x = 0; x < LCD_WIDTH; ++x)
                changed += saved[y][x] != sim_panel[y][x];
        printf("Big %s: %u changed, %u written, %u windows\n",
               text, changed, pixels, (unsigned)lcd_stat_win - wins);
        assert(changed == pixels);
    }

    memcpy(saved, sim_panel, sizeof saved);
    meter_screen_invalidate();
    draw_meter_screen();
    assert(memcmp(saved, sim_panel, sizeof saved) == 0);
    return pixels;
}

/* Force a fresh render of the very same frame as the reference. Redraw
 * calls are not new observations. In particular, the reference must not
 * move the chart or increment the sample count. */
static unsigned check_history_update(bool exact)
{
    memcpy(saved, sim_panel, sizeof saved);
    unsigned start = lcd_stat_px, partial = meter_screen_partial_clear_count;
    draw_meter_screen();
    unsigned pixels = lcd_stat_px - start;
    if (exact) {
        unsigned changed = 0;
        for (unsigned y = 0; y < LCD_HEIGHT; ++y)
            for (unsigned x = 0; x < LCD_WIDTH; ++x)
                changed += saved[y][x] != sim_panel[y][x];
        assert(!meter_screen_last_full_clear && partial == meter_screen_partial_clear_count);
        assert(changed == pixels);
    }
    memcpy(saved, sim_panel, sizeof saved);
    start = lcd_stat_px;
    draw_meter_screen();
    assert(lcd_stat_px == start);
    meter_screen_invalidate();
    draw_meter_screen();
    assert(!memcmp(saved, sim_panel, sizeof saved));
    return pixels;
}

static void test_history(uint8_t layout)
{
    meter_layout = layout;
    meter_reset_minmaxavg();
    meter_screen_invalidate();
    meter_reading = (meter_reading_t){ .unit_suffix = "V", .result_class = METER_RESULT_NORMAL };
    check_history_update(false);
    meter_reading.valid = true;
    unsigned peak = 0, total = 0;
    for (unsigned i = 0; i < 330; i++) {
        /* Cross the histogram threshold, rescale in both directions, slide
         * through a full 300-column ring and change the scale after wrap. */
        int mv = 4100 + (int)(i % 31) * 25;
        if (i == 42) mv = -12000;
        if (i == 306) mv = 103000;
        if (i == 319) mv = -107000;
        meter_reading.value = (float)mv / 1000;
        snprintf(meter_reading.display_str, sizeof meter_reading.display_str,
                 "%.3f", (double)meter_reading.value);
        meter_reading.unit_suffix = i % 17 ? "V" : "mV";
        meter_reading.aux_freq_hz = i % 13 ? 0 : 50;
        ++meter_reading.update_count;
        ++meter_reading.display_update_count;
        unsigned written = check_history_update(true);
        if (written > peak) peak = written;
        total += written;
    }
    printf("%s: 330 pixel-exact updates, mean %u, peak %u writes, repeats zero\n",
           layout == METER_LAYOUT_CHART ? "Graph" : "Stats", total/330, peak);
    assert(total > 0);
    /* Reset while the histogram is visible, including the no-reading case. */
    meter_reset_minmaxavg();
    meter_reading.valid = false;
    check_history_update(true);
    meter_reading.valid = true;
    check_history_update(true);
    meter_reading.result_class = METER_RESULT_OVERLOAD;
    strcpy(meter_reading.display_str, "OL");
    ++meter_reading.display_update_count;
    check_history_update(true);
    meter_reading.result_class = METER_RESULT_NORMAL;
    strcpy(meter_reading.display_str, "4.0000");
    meter_reading.value = 4;
    ++meter_reading.display_update_count;
    check_history_update(true);
    meter_rel_enabled = true;
    meter_rel_reference = meter_reading.value;
    check_history_update(false);
    meter_reading.value += 1;
    ++meter_reading.update_count;
    check_history_update(true);
    meter_rel_enabled = false;
    check_history_update(false);
    lcd_fill_rect(20, 50, 180, 130, 0x1234);
    meter_screen_invalidate();
    check_history_update(false);
}

static void test_resistance(void)
{
    static uint16_t ohms[LCD_HEIGHT][LCD_WIDTH];
    unsigned views[] = {METER_LAYOUT_BIG, METER_LAYOUT_CHART, METER_LAYOUT_STATS,
                        METER_LAYOUT_LIMITS};
    meter_submode = 6;
    for (unsigned i = 0; i < sizeof views / sizeof views[0]; i++) {
        meter_layout = views[i];
        meter_reading = (meter_reading_t){.valid=true, .result_class=METER_RESULT_NORMAL,
                                          .unit_suffix="Ohm", .submode=6};
        meter_reset_minmaxavg();
        meter_screen_invalidate();
        render("223", 223, false);
        memcpy(ohms, sim_panel, sizeof ohms);
        meter_reading.unit_suffix = "kOhm";
        meter_reset_minmaxavg();
        meter_screen_invalidate();
        render("0.223", .223f, false);
        assert(!memcmp(ohms, sim_panel, sizeof ohms));
        assert(!strcmp(meter_reading.display_str, "0.223"));
        render("0.9999", .9999f, false);
        render("1.0000", 1, false);
        render("0.2203", .2203f, false);
        meter_hold_toggle_now();
        assert(meter_hold_is_on() && meter_hold_value > 220 && meter_hold_value < 221);
        render("1.2000", 1.2f, false);
        meter_hold_release();
        meter_reading.result_class = METER_RESULT_OVERLOAD;
        render("OL", 0, false);
    }
    puts("Resistance 0.223 kOhm matches 223 Ohm in all four views");
}

int main(void)
{
    sim_boot();
    sim_step(2500);
    current_mode = MODE_MULTIMETER;
    test_resistance();
    meter_submode = 0;
    test_history(METER_LAYOUT_CHART);
    test_history(METER_LAYOUT_STATS);
    meter_reset_minmaxavg();
    meter_layout = METER_LAYOUT_BIG;
    meter_submode = 0;
    meter_reading = (meter_reading_t){
        .valid = true, .result_class = METER_RESULT_NORMAL, .unit_suffix = "V"
    };
    meter_screen_invalidate();
    render("4.0000", 4, false);
    unsigned peak = render("4.0009", 4.0009f, true); /* also changes Max */
    unsigned digit = render("4.0001", 4.0001f, true);
    assert(digit > 0 && digit < 42 * 70 && peak < 4000);
    unsigned same = render("4.0001", 4.0001f, true);
    assert(same == 0);

    render("4.0002", 4.0002f, true);
    render("-4.0002", -4.0002f, false);
    render("12.345", 12.345f, false);
    render("123.45", 123.45f, false);
    meter_reading.unit_suffix = "mV";
    render("123.45", 123.45f, false);
    meter_reading.aux_freq_hz = 50;
    render("123.45", 123.45f, false);
    meter_reading.result_class = METER_RESULT_OVERLOAD;
    render("OL", 0, false);
    meter_reading.valid = false;
    render("---", 0, false);
    meter_reading.valid = true;
    meter_reading.result_class = METER_RESULT_NORMAL;
    render("123.45", 123.45f, false);
    meter_hold_toggle_now();
    render("123.67", 123.67f, false);
    meter_hold_release();
    meter_rel_enabled = true;
    meter_rel_reference = 123.45f;
    render("123.67", 123.67f, false);
    meter_rel_enabled = false;
    meter_submode = meter_reading.submode = 7;
    meter_reading.unit_suffix = "Ohm";
    assert(meter_continuity_fast());       /* first entry after boot */
    render("0.1", .1f, false);
    assert(!meter_screen_last_continuity_flash); /* no BUZ signal */
    assert(meter_softkey_press(2) && !meter_continuity_fast());
    assert(meter_continuity_threshold() == 10);
    assert(meter_softkey_press(2) && meter_continuity_threshold() == 30);
    render("100.0", 100, false);
    render("0.1", .1f, false);
    assert(meter_screen_last_continuity_flash);
    render("0.2", .2f, true);
    render("100.0", 100, false);
    assert(!meter_screen_last_continuity_flash);

    lcd_fill_rect(30, 50, 260, 100, 0x1234);
    meter_screen_invalidate(); /* overwritten by a popup or another screen */
    render("100.0", 100, false);
    puts("Meter refresh matches full renders");

    /* The simulated IC supplies a frame at entry and every 250 ms. Inject
     * two newer readings before its next frame. The old five-tick gate
     * would keep the first reading on screen throughout this interval. */
    meter_submode = 0;
    sim_step(60);
    for (unsigned i = 1; i <= 2; ++i) {
        meter_reading.value = 4.0f + i * 0.0001f;
        strcpy(meter_reading.display_str, i == 1 ? "4.0001" : "4.0002");
        unsigned update = ++meter_reading.display_update_count;
        sim_step(55);
        assert(meter_screen_last_reading_display_update == update);
    }
    puts("Big view presents both updates within one display tick each");

    meter_submode = 7;
    /* A user override survives changing functions within this session. */
    assert(!meter_continuity_fast() && meter_continuity_threshold() == 30);
    assert(meter_softkey_press(2) && meter_continuity_threshold() == 50);
    assert(meter_softkey_press(2) && meter_continuity_threshold() == 100);
    assert(meter_softkey_press(2) && meter_continuity_fast());
    sim_step(120); /* past the simulated IC's 250 ms frame */
    unsigned frame = meter_reading.display_update_count;
    assert(!meter_screen_last_continuity_flash);
    sim_pc3_tone = true;
    sim_step(55);
    assert(meter_screen_last_continuity_flash);
    sim_pc3_tone = false;
    sim_step(55);
    assert(!meter_screen_last_continuity_flash);
    assert(frame == meter_reading.display_update_count);
    assert(meter_softkey_press(2) && !meter_continuity_fast());
    assert(meter_continuity_threshold() == 10);
    puts("Fast softkey and green indication follow BUZ between meter frames");
    return 0;
}
