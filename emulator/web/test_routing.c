/* Run the real input task against simulated converters. Routing changes
 * only after confirming Enabled in the channel menu. */
#include "fpga.h"
#include "ui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

void sim_boot(void);
void sim_step(int ms);
int sim_key(int id);

static void check(button_id_t key, uint8_t mask, uint8_t trigger)
{
    uint32_t before = fpga_acq_frame_generation();
    if (key != BTN_NONE) {
        int accepted = sim_key(key);
        assert(accepted);
    }
    sim_step(480);
    assert(fpga.channel_mask == mask);
    assert(fpga_acq_trig_source_get() == trigger);
    assert(fpga_acq_frame_generation() != before);

    /* Preset 0 has distinct signals. When both converters see one input,
     * the only difference is their independent +/-1 count jitter. */
    int peak = 0;
    for (unsigned i = 1; i < FPGA_ADC_BUF_SIZE; ++i) {
        int d = abs((int)fpga.ch1_buf[i] - fpga.ch2_buf[i]);
        if (d > peak) peak = d;
    }
    assert(mask == 3 ? peak > 2 : peak <= 2);
}

int main(void)
{
    sim_boot();
    sim_step(2500);
    check(BTN_NONE, 3, 0);
    check(BTN_CH2, 3, 0);
    check(BTN_CH2, 3, 0);   /* dismiss without changing either input */
    check(BTN_CH2, 3, 0);
    check(BTN_OK, 1, 0);
    check(BTN_CH2, 1, 0);
    check(BTN_OK, 3, 0);
    check(BTN_CH1, 3, 0);
    check(BTN_OK, 2, 1);   /* trigger follows CH2 */
    check(BTN_CH1, 2, 1);
    check(BTN_OK, 3, 1);
    check(BTN_CH2, 3, 1);
    check(BTN_OK, 1, 0);   /* trigger follows CH1 */
    check(BTN_CH2, 1, 0);
    check(BTN_OK, 3, 0);
    puts("PASS channel routing and trigger selection");
    return 0;
}
