/* Drive real tasks with both held states and remote-style taps. */
#include "sim.h"
#include "ui.h"
#include "keys.h"
#include "settings_apps.h"
#include "audio_ui.h"
#include "scope_state.h"
#include "fpga.h"
#include "shared_mem.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

void sim_boot(void);
void sim_step(int ms);
int sim_key(int id);
int sim_held(unsigned bits);
const uint8_t *sim_frame(void);

static void press(button_id_t b)
{
    assert(sim_key(b));
    sim_step(150);
}

static void hold(unsigned bits, int ms)
{
    assert(sim_held(bits));
    sim_step(ms);
}

static void shot(const char *name)
{
    FILE *f = fopen(name, "wb");
    assert(f && fwrite(sim_frame(), 4, 320*240, f) == 320*240);
    fclose(f);
}

static uint16_t screen[240][320];

int main(void)
{
    sim_boot();
    sim_step(2500);
    scope_state_t *ss = scope_state_get();
    ss->soft_trigger = false;
    int tb = ss->timebase_idx;
    int level = fpga_acq_trig_q4_get();
    hold(KEY(BTN_PRM),90);
    hold(KEY(BTN_PRM)|KEY(BTN_RIGHT),350);
    shot("build/guide.rgba");
    hold(KEY(BTN_RIGHT),500);
    hold(0,100);
    assert(ss->timebase_idx == tb && fpga_acq_trig_q4_get() == level);
    assert(scope_ui_soft_trigger_offset(fpga_get_ch1_buf()) > 1);
    hold(KEY(BTN_PRM)|KEY(BTN_SELECT),30);
    hold(0,100);
    assert(!scope_ui_soft_trigger_offset(fpga_get_ch1_buf()));
    hold(KEY(BTN_TRIGGER)|KEY(BTN_UP),35);
    hold(KEY(BTN_TRIGGER),20);
    hold(0,100);
    assert(fpga_acq_trig_q4_get() == level+16);
    /* Eight repeats at fixed resolution must not accelerate. */
    level = fpga_acq_trig_q4_get();
    hold(KEY(BTN_TRIGGER)|KEY(BTN_UP),665);
    hold(0,100);
    assert(fpga_acq_trig_q4_get() == level+9*16);
    assert(ss->ch2.enabled);
    hold(KEY(BTN_TRIGGER)|KEY(BTN_CH2),25);
    hold(0,100);
    assert(fpga_acq_trig_source_get() == 1 && ss->ch2.enabled);
    hold(KEY(BTN_TRIGGER)|KEY(BTN_CH1),25);
    hold(0,100);
    assert(!fpga_acq_trig_source_get());
    hold(KEY(BTN_TRIGGER)|KEY(BTN_SELECT),25);
    hold(0,100);
    assert(fpga_acq_trig_q4_get() != level+9*16);
    press(BTN_MENU);
    press(BTN_DOWN);
    press(BTN_OK);
    sim_step(500);
    assert(current_mode == MODE_MULTIMETER);
    hold(KEY(BTN_RIGHT),800);
    hold(0,150);
    assert(meter_submode == 1);
    meter_layout = METER_LAYOUT_BIG;
    /* The opening chord never steps the function or the cursor, even
     * after the repeat deadline. A fresh arrow works with PRM held. */
    hold(KEY(BTN_PRM)|KEY(BTN_LEFT),25);
    assert(meter_picker_active() && meter_layout == METER_LAYOUT_BIG);
    hold(KEY(BTN_PRM)|KEY(BTN_LEFT),450);
    assert(meter_submode == 1 && meter_layout == METER_LAYOUT_BIG);
    assert(sim_panel[45][7] != sim_panel[45][165]);
    hold(KEY(BTN_PRM),50);
    hold(KEY(BTN_PRM)|KEY(BTN_DOWN),100);
    hold(0,100);
    assert(meter_picker_active() && meter_layout == METER_LAYOUT_BIG);
    shot("build/view.rgba");
    press(BTN_OK);
    assert(!meter_picker_active() && meter_layout == METER_LAYOUT_CHART);
    hold(KEY(BTN_PRM),25);
    assert(meter_picker_active());
    hold(KEY(BTN_PRM),450);
    hold(0,100);
    assert(meter_picker_active() && meter_layout == METER_LAYOUT_CHART);
    press(BTN_RIGHT);
    press(BTN_OK);
    assert(meter_layout == METER_LAYOUT_LIMITS && meter_submode == 1);
    press(BTN_PRM);
    press(BTN_UP);
    press(BTN_OK);
    assert(meter_layout==METER_LAYOUT_AUDIO);
    shot("build/audio.rgba");
    press(BTN_SELECT);
    assert(monitor_editing());
    shot("build/audio-options.rgba");
    press(BTN_MENU);
    assert(!monitor_editing());
    press(BTN_MENU);
    press(BTN_DOWN);
    press(BTN_RIGHT);
    press(BTN_OK);
    assert(current_mode == MODE_SETTINGS);
    press(BTN_DOWN);
    press(BTN_OK);
    assert(settings_depth==SOUND_MENU);
    press(BTN_LEFT);
    assert(audio_dirty && audio_config.ui==4);
    press(BTN_RIGHT);
    assert(audio_config.ui==5);
    shot("build/sound.rgba");
    press(BTN_UP);
    press(BTN_OK);
    assert(settings_depth==SOUND_PREVIEW);
    press(BTN_OK);
    shot("build/preview.rgba");
    press(BTN_MENU);
    assert(settings_depth==SOUND_MENU && settings_sub_selected==4);
    press(BTN_UP);
    press(BTN_OK);
    assert(settings_depth==SOUND_EFFECTS);
    press(BTN_OK);
    assert(!(audio_config.enabled&1));
    press(BTN_OK);
    press(BTN_MENU);
    press(BTN_MENU);
    assert(settings_depth==0 && settings_selected==SET_SOUND);
    for (int i=SET_SOUND; i<SET_FLIGHT; ++i) press(BTN_DOWN);
    assert(settings_selected == SET_FLIGHT);
    shot("build/apps.rgba");
    /* An unavailable workspace must leave the original owner untouched. */
    assert(shared_mem_acquire(SHMEM_OWNER_CAN));
    press(BTN_OK);
    assert(shared_mem_owner()==SHMEM_OWNER_CAN && !settings_depth);
    shared_mem_release_can();
    fft_config_t cfg = { .window = FFT_WINDOW_HANNING, .db_range = 80 };
    fft_init(&cfg);
    assert(fft_get_sample_buf());
    for (unsigned run=0;run<2;run++) {
        hold(KEY(BTN_OK),400);
        hold(0,60);
        assert(settings_app_active() && shared_mem_owner() == SHMEM_OWNER_APP);
        hold(KEY(BTN_UP),160);
        hold(0,60);
        shot("build/flight.rgba");
        press(BTN_OK);
        memcpy(screen,sim_panel,sizeof screen);
        sim_step(400);
        assert(!memcmp(screen,sim_panel,sizeof screen));
        press(BTN_OK);
        assert(memcmp(screen,sim_panel,sizeof screen));
        hold(KEY(BTN_MENU),450);
        hold(0,100);
        assert(!settings_app_active() && current_mode == MODE_SETTINGS);
        assert(shared_mem_owner()==SHMEM_OWNER_FFT && fft_get_sample_buf());
        assert(settings_selected == SET_FLIGHT);
        press(BTN_DOWN);
        press(BTN_OK);
        assert(settings_depth == DEPTH_TEAPOT);
        sim_step(1000);
        shot("build/teapot.rgba");
        memcpy(screen,sim_panel,sizeof screen);
        sim_step(400);
        assert(memcmp(screen,sim_panel,sizeof screen));
        press(BTN_MENU);
        assert(settings_selected == SET_TEAPOT && !settings_depth);
        assert(shared_mem_owner()==SHMEM_OWNER_FFT && fft_get_sample_buf());
        press(BTN_UP);
    }
    fft_deinit();
    press(BTN_MENU);
    press(BTN_LEFT);
    press(BTN_DOWN);
    press(BTN_OK);
    assert(current_mode == MODE_OSCILLOSCOPE);
    puts("PASS held states, pan, trigger, meter, both applications and return");
}
