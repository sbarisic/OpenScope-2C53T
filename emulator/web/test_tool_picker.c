/* Link the streaming input/menu objects with delayed stand-ins for the two
 * exclusive FPGA services. The ordinary web simulator has neither service. */
#include "instrument_menu.h"
#include "meter_interlock.h"
#include "battery.h"
#include "can_listen.h"
#include "stream.h"
#include "keys.h"
#include "sim.h"
#include "scope_softkey.h"
#include "scope_state.h"
#include "fpga.h"
#include "font.h"
#include "ui.h"
#include <string.h>
#include <assert.h>
#include <stdio.h>

void sim_boot(void);
void sim_step(int ms);
int sim_key(int id);
int sim_held(unsigned bits);
volatile uint8_t cl_state, cl_error;
static bool streaming, leaving, reject;
static unsigned starts;
/* Only the tool picker objects enable CH1_STREAM. The simulated meter
 * has no live interlock request during navigation. */
bool guard_active(void) { return false; }
void guard_leave(void) {}
void guard_cancel(bool open) { (void)open; }
void guard_ok(uint32_t epoch) { (void)epoch; }
guard_t guard_view(void) { return (guard_t){0}; }
void cl_enter(void)
{
    assert(!streaming && !cl_active());
    if (!reject) { cl_state=CL_RUN; starts++; }
}
void cl_request(bool run, bool leave)
{
    (void)run;
    leaving=leave;
}
void cl_key(unsigned k) { if (k==BTN_MENU || k==CL_KEY_EXIT) cl_request(false,true); }
bool stream_active(void) { return streaming; }
void stream_enter(void)
{
    assert(!cl_active() && !streaming);
    streaming=true;
    starts++;
}
void stream_exit(void) { leaving=true; }

static uint16_t zero[] = {128*256, 127*256};
uint16_t fpga_factory_zero_q8(uint8_t ch) { return zero[ch]; }

static void tap(button_id_t b)
{
    assert(sim_key(b));
    sim_step(150);
}

static void choose(unsigned target)
{
    if (!menu_current().root) tap(BTN_MENU);
    if (menu_current().row/3!=target/3) tap(BTN_RIGHT);
    for (int i=0;i<2 && menu_current().row!=target;i++) tap(BTN_DOWN);
    assert(menu_current().row==target);
    tap(BTN_OK);
}

static void save_panel(const char *file)
{
    FILE *f=fopen(file,"wb");
    assert(f);
    fprintf(f,"P6\n320 240\n255\n");
    for (int y=0;y<240;y++) for (int x=0;x<320;x++) {
        unsigned c=sim_panel[y][x];
        fputc((c>>11)*255/31,f);
        fputc(((c>>5)&63)*255/63,f);
        fputc((c&31)*255/31,f);
    }
    fclose(f);
}

static void test_runtime_bar(void)
{
    extern battery_runtime_t sim_runtime;
    static uint16_t before[16][320];
    assert(font_string_width("255%",&font_small)<=33);
    assert(font_string_width("99h55min",&font_small)<=60);
    choose(DEST_METER);
    draw_status_bar();
    memcpy(before,sim_panel,sizeof before);
    sim_runtime=(battery_runtime_t){.minutes=90,.state=RUN_ESTIMATE};
    draw_status_bar();
    assert(memcmp(before,sim_panel,sizeof before));
    for (int y=0;y<16;y++)
        assert(!memcmp(before[y],sim_panel[y],227*sizeof(uint16_t)));
    save_panel("build/battery-header.ppm");
    sim_runtime=(battery_runtime_t){.state=RUN_UNSTEADY};
    draw_status_bar();
    assert(!memcmp(before,sim_panel,sizeof before));
    choose(DEST_SCOPE);
    puts("PASS runtime header widths, GEN clearance and stale-pixel removal");
}

static void test_trigger_voltage(void)
{
    scope_state_t *ss=scope_state_get();
    ss->ch1.vdiv_idx=4;
    ss->ch1.probe=PROBE_10X;
    ss->ch2.vdiv_idx=0;
    ss->ch2.probe=PROBE_1X;
    active_channel=1;
    assert(fpga_apply_trigger_source(0) && fpga_apply_trigger_q4(148*16));
    tap(BTN_TRIGGER);
    assert(menu_current().root==IM_TRIGGER);
    save_panel("build/trigger.ppm");
    tap(BTN_UP); tap(BTN_RIGHT); tap(BTN_OK);
    assert(scope_trig_level_focus);
    const softkey_t *key=&scope_softkey_bar()->key[2];
    char value[SOFTKEY_VALUE_MAX];
    key->value(value,sizeof value);
    assert(!strcmp(value,"1.564V"));
    tap(BTN_UP);
    save_panel("build/trigger-adjust.ppm");
    key->value(value,sizeof value);
    assert(!strcmp(value,"1.642V"));
    assert(fpga_apply_trigger_source(1) && fpga_apply_trigger_q4(126*16));
    key->value(value,sizeof value);
    assert(!strcmp(value,"-0.40mV"));
    zero[1]=0;
    key->value(value,sizeof value);
    assert(!strcmp(value,"No ref"));
    zero[1]=127*256;
    for (unsigned r=0;r<VDIV_COUNT;r++) {
        ss->ch2.vdiv_idx=r;
        for (unsigned probe=0;probe<PROBE_COUNT;probe++) {
            ss->ch2.probe=probe;
            for (int q=1;q<=254;q++) {
                fpga_apply_trigger_q4(q*16);
                key->value(value,sizeof value);
                assert(font_string_width(value,&font_medium)<=SOFTKEY_CELL_W-5);
            }
        }
    }
    scope_softkeys_timeout();
    key->value(value,sizeof value);
    assert(strchr(value,'>'));
    puts("PASS trigger voltage menu, arrows, source, no reference and label widths");
}

int main(void)
{
    sim_boot();
    sim_step(2500);
    test_runtime_bar();
    extern battery_runtime_t sim_runtime;
    sim_runtime=(battery_runtime_t){.minutes=185,.state=RUN_ESTIMATE};
    menu_tools(1);
    sim_step(250);
    tap(BTN_DOWN);
    tap(BTN_OK);
    assert(menu_current().child==IM_BATTERY);
    save_panel("build/battery.ppm");
    tap(BTN_RIGHT);
    tap(BTN_DOWN);
    assert(menu_current().child==IM_BATTERY);
    save_panel("build/mark.ppm");
    tap(BTN_MENU); tap(BTN_MENU); tap(BTN_MENU); tap(BTN_MENU);
    assert(!menu_current().root);
    sim_runtime=(battery_runtime_t){0};
    puts("PASS simulated battery runtime screen, reset dialog and return");
    tap(BTN_MENU);
    save_panel("build/modes.ppm");
    tap(BTN_MENU);
    tap(BTN_SELECT); tap(BTN_UP); tap(BTN_RIGHT); tap(BTN_UP);
    save_panel("build/readout.ppm");
    tap(BTN_SELECT);
    const unsigned source[]={DEST_SCOPE,DEST_METER,DEST_GENERATOR,DEST_SETTINGS};
    for (unsigned i=0;i<4;i++) {
        for (unsigned d=DEST_CAN;d<=DEST_STREAM;d++) {
            choose(source[i]);
            for (int pass=0;pass<2;pass++) {
                unsigned tool=pass ? DEST_STREAM+DEST_CAN-d : d;
                unsigned before=starts;
                choose(tool);
                assert(!menu_current().root && starts==before+1);
                assert(cl_active()==(tool==DEST_CAN) && streaming==(tool==DEST_STREAM));
                if (pass) {
                    assert(sim_held(KEY(BTN_MENU))); sim_step(560);
                    assert(sim_held(0)); sim_step(120);
                } else tap(tool==DEST_CAN ? BTN_MENU : BTN_OK);
                sim_step(350);
                assert(leaving && !menu_current().root);
                cl_state=CL_OFF;
                streaming=leaving=false;
                sim_step(250);
                assert(menu_current().root==IM_RETURN && menu_current().row==tool);
                tap(BTN_MENU);
                assert(menu_current().root==IM_RETURN && starts==before+1);
            }
        }
    }
    reject=true;
    choose(DEST_CAN);
    assert(menu_current().root && !cl_active());
    choose(DEST_SCOPE);
    assert(current_mode==MODE_OSCILLOSCOPE && !menu_current().root);
    test_trigger_voltage();
    puts("PASS simulated tool entry, deferred exits, selection on return, rejected CAN");
}
