/* Real input/display tasks, simulated converters and LCD. */
#include "sim.h"
#include "instrument_menu.h"
#include "scope_layout.h"
#include "scope_strip.h"
#include "acquire_rate.h"
#include "keys.h"
#include "lcd.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

void sim_boot(void);
void sim_step(int ms);
int sim_key(int id);
int sim_held(unsigned bits);
extern bool sim_reject_rate;

static void tap(button_id_t b)
{
    assert(sim_key(b));
    sim_step(150);
}

static void go(unsigned dest)
{
    tap(BTN_MENU);
    assert(menu_current().root==IM_MODES);
    if (menu_current().row>=3) tap(BTN_LEFT);
    for (int i=0;i<2 && menu_current().row!=dest%3;i++) tap(BTN_DOWN);
    if (dest>=3) tap(BTN_RIGHT);
    assert(menu_current().row==dest);
    tap(BTN_OK);
    assert(!menu_current().root);
    assert(current_mode==(dest==DEST_SETTINGS?MODE_SETTINGS:dest));
}

static void rate_matrix(void)
{
    for (unsigned code=0;code<21;code++) {
        assert(acquire_allowed(FPGA_ACQ_PLAIN,code));
        assert(acquire_target(FPGA_ACQ_PLAIN,code)==code);
        assert(acquire_target(FPGA_ACQ_PEAK,code)==(code<9?7:code));
        assert(acquire_target(FPGA_ACQ_AVERAGE,code)==(code<11?11:code));
        for (int mode=0;mode<3;mode++) for (int dir=-1;dir<=1;dir+=2) {
            unsigned next=acquire_step(mode,code,dir);
            assert(next==code || acquire_allowed(mode,next));
            if (next!=code) assert(((int)next-(int)code)*dir>0);
            for (int i=code+dir;i>=0 && i<21 && i!=(int)next;i+=dir)
                assert(!acquire_allowed(mode,i));
        }
    }
}

static void clip(void)
{
    uint16_t src[10][12];
    for (int i=0;i<10;i++) for (int j=0;j<12;j++) src[i][j]=10+i*12+j;
    lcd_fill_rect(1,2,12,10,1);
    lcd_protect(3,5,7,4);
    lcd_fill_rect(1,2,12,10,2);
    lcd_set_pixel(4,5,3);
    assert(sim_panel[5][4]==1 && sim_panel[5][10]==2);
    lcd_blit_rect(1,2,12,10,&src[0][0]);
    for (int y=2;y<12;y++) for (int x=1;x<13;x++)
        assert(sim_panel[y][x]==((x>=3 && x<10 && y>=5 && y<9)?1:src[y-2][x-1]));
    lcd_protect(0,0,0,0);
}

int main(void)
{
    sim_boot();
    sim_step(2500);
    rate_matrix();
    const unsigned modes[]={DEST_SCOPE,DEST_METER,DEST_GENERATOR,DEST_SETTINGS};
    for (int i=0;i<4;i++) for (int j=0;j<4;j++) {
        go(modes[i]); go(modes[j]);
    }
    go(DEST_SCOPE);
    scope_state_t *ss=scope_state_get();
    /* A tap on an opener and a direction in the same scan must not
     * leak into either the instrument or the new menu. */
    unsigned old_rate=ss->timebase_idx;
    assert(sim_held(KEY(BTN_CH2)|KEY(BTN_RIGHT))); sim_step(430);
    assert(menu_current().root==IM_CH2 && menu_current().row==0 && !menu_current().child);
    assert(ss->timebase_idx==old_rate && ss->ch2.enabled);
    assert(sim_held(0)); sim_step(80);
    tap(BTN_MENU);
    assert(sim_held(KEY(BTN_PRM))); sim_step(380);
    assert(sim_held(0)); sim_step(100);
    assert(!menu_current().root);
    tap(BTN_PRM);
    assert(menu_current().root==IM_VIEW);
    tap(BTN_MOVE);
    assert(menu_current().root==IM_ARROWS);
    tap(BTN_MENU);
    scope_bars_mode_set(SCOPE_BARS_AUTO);
    sim_step(6000);
    tap(BTN_CH2); tap(BTN_UP); tap(BTN_RIGHT);
    assert(menu_current().child==IM_ACQUIRE);
    uint32_t gen=fpga_acq_frame_generation();
    static uint16_t before[240][320];
    memcpy(before,sim_panel,sizeof before);
    sim_step(5200);
    assert(fpga_acq_frame_generation()!=gen && menu_current().child==IM_ACQUIRE);
    for (int i=80;i<180;i++) assert(!memcmp(&before[i][8],&sim_panel[i][8],304*2));
    tap(BTN_MENU);
    assert(menu_current().root==IM_CH2 && !menu_current().child);
    assert(sim_held(KEY(BTN_MENU))); sim_step(560);
    assert(menu_current().root==IM_MODES);
    assert(sim_held(0)); sim_step(150);
    assert(menu_current().root==IM_MODES);
    tap(BTN_MENU);
    assert(!menu_current().root && memcmp(before[112],sim_panel[112],640));

    tap(BTN_SELECT); tap(BTN_UP); tap(BTN_OK);
    assert(menu_current().child==IM_READOUT);
    int preset=scope_strip_preset_get();
    tap(BTN_DOWN);
    assert(scope_strip_preset_get()==preset);
    tap(BTN_OK);
    assert(scope_strip_preset_get()!=preset && !menu_current().root);
    tap(BTN_TRIGGER); tap(BTN_DOWN); tap(BTN_RIGHT); tap(BTN_UP); tap(BTN_OK);
    assert(ss->trigger.source==1 && ss->trigger.edge==TRIG_FALLING);
    tap(BTN_CH1); tap(BTN_DOWN); tap(BTN_OK);
    assert(!active_channel && fpga.channel_mask==3);
    tap(BTN_CH2); tap(BTN_UP); tap(BTN_UP); tap(BTN_RIGHT);
    int probe=ss->ch2.probe;
    tap(BTN_DOWN); tap(BTN_OK);
    assert(ss->ch2.probe!=probe);
    tap(BTN_PRM); tap(BTN_UP); tap(BTN_OK);
    assert(scope_view==SCOPE_VIEW_XY);
    tap(BTN_PRM); tap(BTN_DOWN); tap(BTN_OK);
    assert(scope_view==SCOPE_VIEW_TIME);

    assert(fpga_apply_timebase(8));
    ss->timebase_idx=8;
    tap(BTN_CH2); tap(BTN_UP); tap(BTN_RIGHT); tap(BTN_DOWN);
    assert(fpga_acq_rate_idx_get()==8 && fpga_acq_mode_requested()==FPGA_ACQ_PLAIN);
    sim_reject_rate=true;
    tap(BTN_OK);
    assert(ss->timebase_idx==8 && fpga_acq_mode_requested()==FPGA_ACQ_PLAIN);
    sim_reject_rate=false;
    tap(BTN_CH1); tap(BTN_UP); tap(BTN_RIGHT); tap(BTN_DOWN); tap(BTN_OK);
    assert(ss->timebase_idx==7 && fpga_acq_mode_requested()==FPGA_ACQ_PEAK);
    tap(BTN_RIGHT); assert(ss->timebase_idx==9);
    tap(BTN_LEFT); assert(ss->timebase_idx==7);
    tap(BTN_OK); assert(!ss->running);
    tap(BTN_CH2); tap(BTN_UP); tap(BTN_RIGHT); tap(BTN_DOWN); tap(BTN_OK);
    assert(!ss->running && ss->timebase_idx==11 && fpga_acq_mode_requested()==FPGA_ACQ_AVERAGE);
    tap(BTN_LEFT); assert(ss->timebase_idx==11);
    tap(BTN_CH1); tap(BTN_UP); tap(BTN_RIGHT); tap(BTN_DOWN); tap(BTN_OK);
    tap(BTN_LEFT); assert(!ss->running && ss->timebase_idx==10);
    clip();
    puts("PASS instrument transitions, overlays, cascades, holds and acquisition matrix");
}
