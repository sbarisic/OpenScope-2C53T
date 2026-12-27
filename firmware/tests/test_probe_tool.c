#include <assert.h>
#include <stdio.h>
#include "signal_gen.h"
#include "probe_tool.h"
#define PROBE_HOST
#define taskENTER_CRITICAL()
#define taskEXIT_CRITICAL()
#define MASK_PF_EMPTY 0
#define scope_mask_state() 0
#define stream_active() false
#define stream_pending() false
#define pair_test_active() pairing
#define fw_loader_busy() installing
#define fpga_holdlog_active() false
#define meter_autoselect_is_running() false
#define display_snapshot_ok() false
#define xTaskGetTickCount() 100
#define settings_invalidate()
static bool pairing, installing, restore_fail;
static struct { bool initialized,bus_released; } fpga={true,false};
static siggen_config_t gen = {SIGGEN_SINE,123,1,0,45,false};
static int lane=-1;
volatile int8_t settings_depth;
volatile device_mode_t current_mode = MODE_SETTINGS;
void scope_show_popup(const char *text) { (void)text; }
bool ui_request_redraw_all(void) { return true; }
const siggen_config_t *siggen_get_config(void) { return &gen; }
void siggen_init(const siggen_config_t *cfg) { gen=*cfg; }
void siggen_enable(bool on) { gen.output_enabled=on; }
bool fpga_probe_setup(int ch)
{
    assert(!gen.output_enabled);
    if (ch<0 && restore_fail) return false;
    lane=ch;
    return true;
}
#include "../src/ui/probe_tool.c"
int main(void)
{
    assert(probe_shell_enter());
    probe_open(0);
    assert(!probe_active());
    probe_shell_leave();
    pairing=true;
    probe_open(0);
    assert(!probe_active());
    pairing=false;
    installing=true;
    probe_open(0);
    assert(!probe_active());
    installing=false;
    gen.output_enabled=true;
    probe_open(0);
    assert(!probe_active() && gen.output_enabled);
    gen.output_enabled=false;
    probe_open(0);
    assert(probe_active() && !probe_shell_enter() && !gen.output_enabled);
    probe_key(BTN_OK);
    assert(lane==0 && gen.output_enabled && gen.frequency_hz==1000);
    probe_key(BTN_CH2);
    assert(lane==-1 && !gen.output_enabled && gen.frequency_hz==123);
    probe_key(BTN_OK);
    assert(lane==1);
    probe_service(1601);
    assert(!gen.output_enabled && lane==-1);
    probe_key(BTN_OK);
    invalid=true;
    probe_service(200);
    assert(!gen.output_enabled);
    probe_key(BTN_OK);
    valid_tick=60080;
    probe_service(60100);
    assert(!gen.output_enabled);
    probe_key(BTN_OK);
    restore_fail=true;
    probe_key(BTN_MENU);
    assert(!gen.output_enabled && probe_active());
    restore_fail=false;
    probe_key(BTN_MENU);
    assert(!probe_active() && lane==-1 && !settings_depth && gen.waveform==SIGGEN_SINE);
    puts("PASS probe exclusivity, consent, timeout, invalidation and recovery");
}
