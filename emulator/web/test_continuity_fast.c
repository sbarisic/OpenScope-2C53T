/* Run the real buzzer decision code with synthetic EXINT counts. The host
 * has no GPIO or PWM. A snapshot counter catches even an unused frame read. */
#define EMULATOR_BUILD 1
#include "../../firmware/src/drivers/continuity_buzzer.c"
#include <assert.h>
#include <stdio.h>

volatile device_mode_t current_mode = MODE_MULTIMETER;
volatile uint8_t meter_submode = 7;
static unsigned breaks;
void audio_break(void) { ++breaks; }
static bool busy, fast = true;
static unsigned reads;
static meter_reading_t frame = {
    .valid = true, .submode = 7, .result_class = METER_RESULT_NORMAL,
    .unit_suffix = "Ohm", .value = 0.1f
};

bool fpga_meter_transition_busy(void) { return busy; }
bool meter_continuity_fast(void) { return fast; }
float meter_continuity_threshold(void) { return 30; }
bool meter_data_snapshot(meter_reading_t *out)
{
    ++reads;
    ++frame.update_count;
    *out = frame;
    return true;
}
bool meter_continuity_is_short(const meter_reading_t *r, float threshold)
{
    return r->value < threshold;
}

static bool sample(unsigned ms, unsigned edges)
{
    pc3_edges += edges;
    return continuity_short_active(ms);
}

int main(void)
{
    hw_detect_reset();
    assert(!sample(0, 0));                 /* low resistance cannot start Fast */
    assert(!sample(1, 1));                 /* reject a single stray edge */
    frame.value = 4700.0f;
    assert(sample(2, 2));                  /* start despite stale high reading */
    for (unsigned t = 3; t <= 1500; ++t)
        assert(sample(t, 2));              /* no reading-based veto */
    assert(sample(1506,0));
    assert(sample(1508,2));
    for (unsigned t=1509;t<=1515;t++) assert(sample(t,2));
    assert(breaks==1);
    assert(sample(1619, 0));
    assert(!sample(1620, 0));              /* release after 105 ms */
    busy = true;
    assert(!sample(1606, 8));
    busy = false;
    assert(!sample(1607, 0));
    assert(sample(1608, 2));
    current_mode = MODE_OSCILLOSCOPE;
    assert(!sample(1609, 2));
    assert(!continuity_buzzer_pc3_active());
    current_mode = MODE_MULTIMETER;
    meter_submode = 0;
    assert(!sample(1610, 2));
    assert(reads == 0);

    meter_submode = 7;
    fast = false;
    frame.value = 0.1f;
    assert(sample(1611, 0));               /* numeric fallback still works */
    fast = true;
    assert(!sample(1612, 0));              /* no inherited fallback latch */
    assert(sample(1613, 2));
    frame.value = 47.0f;
    fast = false;
    for (unsigned t = 1614; t < 2814; ++t)
        assert(sample(t, 2));              /* fresh veto window */
    assert(!sample(2814, 2));              /* numeric mode still mutes */
    fast = true;
    assert(sample(2815, 2));               /* ignore previous mute */
    puts("Fast continuity: PC3 only, zero frame reads, numeric modes preserved");
    return 0;
}
