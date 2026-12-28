/* Real SDR navigation and rasterization with an in-memory LCD and mock tuner. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "receiver.h"
#include "font.h"

static unsigned switches,retunes,mutes,draws,tick;
static bool wide=true;
bool radio_wide(void) {return wide;}
static void app_switch(void) {switches++;}
static void mute(void) {mutes++;}
static void tune(unsigned hz);
static uint32_t radio_saved=UINT32_MAX;
static bool save_ok;
#include "menu_prefs.h"
uint32_t menu_pref_read(unsigned id) {assert(id==PREF_RADIO);return radio_saved;}
bool menu_pref_save(unsigned id,uint32_t v)
{
    assert(id==PREF_RADIO && menu_valid(id,v));
    if(save_ok) radio_saved=v;
    return save_ok;
}
#include "battery.h"
static battery_info_t bat={.mv=3800,.pct=62,.state=BAT_IDLE};
static battery_runtime_t run;
battery_info_t battery_info(void) {return bat;}
battery_runtime_t battery_runtime(void) {return run;}
uint8_t battery_is_critical(void) {return bat.low>=10;}
#define RADIO_UI_TEST
#include "../src/sdr/radio_app.c"
static void tune(unsigned hz) {center=hz;retunes++;clipped=false;}

static radio_storage storage;
static uint16_t screen[240][320];
static const char *output;
void lcd_set_pixel(uint16_t x,uint16_t y,uint16_t color)
{
    assert(x<320 && y<240);
    screen[y][x]=color;
    draws++;
}
void lcd_fill_rect(uint16_t x,uint16_t y,uint16_t w,uint16_t h,uint16_t color)
{
    assert(x+w<=320 && y+h<=240);
    for(unsigned j=y;j<y+h;j++) for(unsigned i=x;i<x+w;i++) screen[j][i]=color;
    draws++;
}
void lcd_blit_rect(uint16_t x,uint16_t y,uint16_t w,uint16_t h,const uint16_t *p)
{
    assert(x+w<=320 && y+h<=240);
    for(unsigned j=0;j<h;j++) memcpy(&screen[y+j][x],p+j*w,2*w);
    draws++;
}
void lcd_index_palette(const uint16_t *colors,uint8_t *shadow)
{
    (void)colors; (void)shadow;
}
void lcd_index_rows(uint16_t y,uint16_t h,const uint8_t *row,
                    const uint16_t *colors,const uint8_t *shadow)
{
    (void)shadow;
    assert(y>=60 && y+h<=180);
    for(unsigned j=y;j<y+h;j++) for(unsigned i=0;i<320;i++) screen[j][i]=colors[*row++];
    draws++;
}
static void snapshot(const char *name)
{
    if(!output) return;
    char path[512];
    snprintf(path,sizeof path,"%s/%s.rgb565",output,name);
    FILE *f=fopen(path,"wb");
    assert(f && fwrite(screen,sizeof screen,1,f)==1);
    fclose(f);
}
static void key(unsigned k)
{
    tick+=300;
    action(k,tick);
    render(tick);
}
/* A navigation delta or dismissed overlay must match a fresh page, down
 * to every LCD pixel. Force the same plot data for both passes. */
static void check_paint(void)
{
    static uint16_t incremental[240][320];
    memcpy(incremental,screen,sizeof screen);
    redraw=plot_dirty=true;
    render(tick);
    assert(!memcmp(incremental,screen,sizeof screen));
}
static void check_choices(void)
{
    char buf[16];
    for(unsigned id=RK_STEP;id<=RK_BACK;id++) {
        assert(font_string_width(titles[id],&font_small)<=75);
        picker=id;
        unsigned n=id<=RK_SNAP?options():2;
        for(unsigned i=0;i<n;i++)
            assert(font_string_width(value_text(id,i,buf),&font_medium)<=75);
    }
    picker=0;
}
static void exercise(void)
{
    selection=span=zoom=filter=0; step=3; snap=true; volume=4; range=2;
    frequency=162000; dial=105400;
    online=parked=wide=redraw=true;
    view(HOME);
    render(tick);
    for(unsigned i=0;i<7;i++) {
        assert(app_icons[menu[i]] && font_string_width(names[menu[i]],&font_medium)+22<=151);
        selection=i;render(tick);check_paint();
    }
    selection=0;render(tick);
    for(unsigned i=0;i<sizeof names/sizeof names[0];i++)
        assert(107+font_string_width(names[i],&font_small)<=227);
    assert(font_string_width("100%",&font_small)<=33);
    assert(font_string_width("99h59min",&font_small)<=60);
    assert(screen[15][289]==LIVE && screen[15][317]==PANEL);
    run=(battery_runtime_t){.state=RUN_ESTIMATE,.minutes=90};
    render(tick);
    unsigned ink=0;
    for(unsigned y=2;y<15;y++) for(unsigned x=227;x<287;x++) ink+=screen[y][x]!=PANEL;
    assert(ink);
    check_paint();
    bat.usb=1;
    render(tick);
    check_paint();
    for(unsigned y=2;y<15;y++) for(unsigned x=227;x<287;x++) assert(screen[y][x]==PANEL);
    bat.pct=104;bat.state=BAT_CHARGING;render(tick);
    assert(screen[15][317]==ACCENT);
    bat=(battery_info_t){.mv=3800,.pct=62,.state=BAT_IDLE};
    run=(battery_runtime_t){0};
    render(tick);
    check_paint();
    snapshot("home");
    unsigned before=draws;
    render(tick);
    assert(before==draws);
    key(BTN_OK);
    assert(page==SPECTRUM);
    /* Check every plotted level with the newest row across the ring wrap. */
    ram->plot.row=1;
    for(unsigned x=0;x<320;x++) ram->plot.rows[0][x]=x%121;
    graph();
    for(unsigned x=0;x<320;x++) {
        assert(screen[123][x]==palette[x%121]);
        assert(screen[124][x]==screen[123][x]);
        assert(screen[125][x]==palette[0]);
    }
    ram->plot.row=0;
    unsigned noise=42;
    for(int y=0;y<56;y++) for(int x=0;x<320;x++) {
        int d=x-160,a=x-65,b=x-245+y/6;
        noise=noise*1664525u+1013904223u;
        ram->plot.rows[y][x]=6+(noise>>29)+1000/(10+d*d)+
            640/(12+a*a)+2000/(28+b*b);
    }
    plot_dirty=true;render(tick);
    snapshot("spectrum");
    for(unsigned x=0;x<320;x++) {
        assert(screen[123][x]==screen[124][x]);
        for(unsigned y=0;y<56;y++)
            assert(screen[124+y][x]==palette[ram->plot.rows[55-y][x]]);
    }
    assert(screen[100][160]==screen[124][160]);
    unsigned epoch=retunes;
    key(BTN_MOVE); key(BTN_DOWN);
    assert(picker==RK_STEP && choice==5 && step==3);
    check_paint();
    snapshot("step");
    key(BTN_MENU);
    assert(!picker && step==3 && retunes==epoch);
    check_paint();
    key(BTN_SELECT); key(BTN_DOWN); key(BTN_OK);
    assert(span==1 && retunes==epoch+1);
    key(BTN_TRIGGER);key(BTN_RIGHT);key(BTN_OK);
    assert(range==3 && retunes==epoch+2);
    check_paint();
    key(BTN_PRM);
    assert(page==AM);
    key(BTN_TRIGGER);key(BTN_UP);key(BTN_OK);
    assert(filter==2);
    key(BTN_TRIGGER);snapshot("filter");key(BTN_MENU);
    snapshot("am");
    key(BTN_SELECT);
    snapshot("volume");
    key(BTN_UP);key(BTN_UP);key(BTN_UP);
    assert(choice==10 && volume==4);
    key(BTN_DOWN);
    unsigned muted=mutes;
    key(BTN_OK);
    assert(volume==0 && mutes==muted+1);
    check_paint();
    key(BTN_PRM);assert(page==SPECTRUM);
    key(BTN_MENU);key(BTN_DOWN);key(BTN_OK);
    assert(page==SCAN);
    key(BTN_MOVE);key(BTN_RIGHT);key(BTN_OK);
    assert(zoom==1);
    key(BTN_TRIGGER);key(BTN_DOWN);key(BTN_OK);
    assert(!snap);
    done=true;key(BTN_SELECT);assert(!done);
    snapshot("scan");
    done=true;key(BTN_PRM);
    assert(page==SPECTRUM && from_scan);
    key(BTN_MENU);assert(page==SCAN && done);
    key(BTN_MENU);key(BTN_RIGHT);key(BTN_OK);
    assert(page==CLOCK);
    ram->clock.out.frames=43;
    epoch=retunes;
    hungary=(hga_result){.accepted=1,.date={2026,12,25,23,26,10,0},.updated=tick};
    ram->clock.out.aligned=1;
    ram->clock.tick=10*80;
    render(tick);
    snapshot("clock");
    key(BTN_MOVE); key(BTN_SELECT);
    assert(details && ram->clock.out.frames==43 && epoch==retunes);
    key(BTN_MOVE);
    assert(!details && ram->clock.out.frames==43 && epoch==retunes);
    check_paint();
    key(BTN_MOVE);
    key(BTN_PRM);key(BTN_OK);
    assert(page==CLOCK && !details);
    key(BTN_MENU);key(BTN_DOWN);key(BTN_OK);
    assert(page==SETTINGS);
    snapshot("settings");
    key(BTN_OK); key(BTN_DOWN);
    assert(pref_choice==5 && range==3);
    snapshot("radio-range");
    key(BTN_MENU); assert(!pref_choice && range==3);
    check_paint();
    key(BTN_DOWN);key(BTN_OK);key(BTN_UP);key(BTN_OK);
    assert(snap);
    key(BTN_DOWN); key(BTN_OK); key(BTN_DOWN);
    snapshot("radio-filter");
    key(BTN_OK); assert(filter==0);
    key(BTN_DOWN);key(BTN_OK);key(BTN_UP);key(BTN_OK);
    assert(volume==10);
    key(BTN_DOWN); save_ok=false; key(BTN_OK); assert(pref_notice==SAVE_ERROR);
    save_ok=true; key(BTN_OK); assert(pref_notice==SAVE_OK);
    snapshot("radio-save");
    volume=range=0; snap=false;
    radio_preferences_load();
    assert(range==3 && volume==10 && snap);
    key(BTN_DOWN); key(BTN_OK); assert(details);
    key(BTN_MENU); assert(!details && page==SETTINGS);
    key(BTN_MENU);key(BTN_LEFT);key(BTN_OK);
    assert(page==FM);
    key(BTN_PRM);assert(seek_left && dial==105500);
    key(BTN_PRM);assert(!seek_left && dial==105400);
    key(BTN_MOVE); key(BTN_DOWN); key(BTN_OK);
    assert(fm_step==1);
    fm_step=0;
    volume=6;ram->fm.quality=6;ram->fm.level=47;
    render(tick);
    snapshot("fm");
    before=draws;render(tick);assert(before==draws);
    dial=FM_MAX;key(BTN_RIGHT);assert(dial==FM_MIN && painted_dial==14);
    check_paint();
    key(BTN_LEFT);assert(dial==FM_MAX && painted_dial==306);
    check_paint();
    key(BTN_MENU);wide=false;key(BTN_OK);key(BTN_MOVE);
    assert(page==FM && !picker);
    key(BTN_PRM);assert(page==HOME);
    unsigned prior=switches;
    key(BTN_DOWN);key(BTN_OK);key(BTN_PRM);
    assert(page==RETURN && prior==switches);
    key(BTN_MENU);assert(page==HOME && switches==prior);
    key(BTN_OK);key(BTN_OK);
    assert(switches==prior+1 && page==REFUSED);
    key(BTN_PRM);assert(page==HOME);
}
int main(int argc,char **argv)
{
    ram=&storage;
    check_choices();
    for(unsigned i=0;i<THEME_COUNT;i++) {
        theme_init(i); radio_theme=theme_get(); init_palette();
        output=argc==2 && !i ? argv[1]:NULL;
        exercise();
    }
    puts("Radio UI passed all themes");
}
