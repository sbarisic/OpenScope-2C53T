#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "power_dialog.h"
#include "meter_picker.h"
#include "mode_picker.h"
#include "battery_mark.h"

uint16_t battery_full_mv;
static uint16_t measured;
static unsigned saves;
uint16_t battery_read_mv(void) { return measured; }
bool battery_save_full(uint16_t mv)
{
    ++saves;
    if (mv==3800) return false;
    battery_full_mv=mv;
    return true;
}
void lcd_protect(uint16_t x,uint16_t y,uint16_t w,uint16_t h)
{
    assert(!x && ((!w && !h && !y) || (y==18 && w==320 && h==222)));
}

static uint16_t panel[240][320], expected[240][320];
static unsigned writes;
static unsigned x0, y0, x1, y1;
void lcd_set_pixel(uint16_t x,uint16_t y,uint16_t c)
{
    assert(x>=x0 && x<x1 && y>=y0 && y<y1);
    panel[y][x]=c;
    ++writes;
}
void lcd_blit_rect(uint16_t x,uint16_t y,uint16_t w,uint16_t h,const uint16_t *p)
{
    for (unsigned j=0;j<h;++j) for (unsigned i=0;i<w;++i) lcd_set_pixel(x+i,y+j,*p++);
}
void lcd_fill_rect(uint16_t x,uint16_t y,uint16_t w,uint16_t h,uint16_t c)
{
    for (unsigned j=0;j<h;++j) for (unsigned i=0;i<w;++i) lcd_set_pixel(x+i,y+j,c);
}
/* Measure ink, including antialiasing, independently of glyph advances. */
static void check_center(int x,int y,int w,int h,int tolerance)
{
    int l=w,r=-1,t=h,b=-1;
    for (int j=0;j<h;j++) for (int i=0;i<w;i++) {
        if (panel[y+j][x+i]==panel[y][x]) continue;
        if (i<l) l=i;
        if (i>r) r=i;
        if (j<t) t=j;
        if (j>b) b=j;
    }
    assert(r>=l && b>=t);
    assert(abs(l-(w-1-r))<=tolerance && abs(t-(h-1-b))<=tolerance);
}

static void test_picker(int emit)
{
    const theme_t *th=theme_get();
    for (int y=0;y<240;y++) for (int x=0;x<320;x++) panel[y][x]=th->background;
    for (unsigned m=0;m<METER_SUBMODE_COUNT;m++) {
        x0=6+158*(m/6); y0=44+27*(m%6); x1=x0+150; y1=y0+24;
        unsigned width=font_string_width(picker_names[m],&font_medium)+22;
        assert(width<=150);
        for (unsigned sel=0;sel<2;sel++) {
            bool selected=sel==(m==0);
            draw_picker_tile(x0,y0,150,24,picker_names[m],picker_icons[m],selected,false,th);
            assert(panel[y0][x0]==(selected?th->highlight:th->status_bar_bg));
            check_center(x0,y0,150,24,3);
            check_center(x0+(150-width)/2+22,y0,width-22,24,4);
        }
    }
    if (emit) fwrite(panel,1,sizeof panel,stdout);
    x0=6; y0=44; x1=x0+150; y1=y0+52;
    for (unsigned v=0;v<METER_LAYOUT_COUNT;v++) {
        for (int state=0;state<3;state++) {
            bool selected=state==1, disabled=state==2;
            if (disabled && v!=METER_LAYOUT_FUSE && v!=METER_LAYOUT_AUDIO) continue;
            const char *label=disabled ? (v==METER_LAYOUT_FUSE ? "Fuse (DC V only)" : "Audio (V/Ohm)") : meter_view_names[v];
            unsigned width=font_string_width(label,&font_medium)+22;
            assert(width<=150);
            meter_view_tile(x0,y0,150,52,v,selected,disabled,th);
            check_center(x0,y0,150,52,4);
            uint16_t bg=selected?th->highlight:th->status_bar_bg;
            uint16_t ink=selected?th->background:disabled?th->text_secondary:th->highlight;
            unsigned pixels=0;
            for (unsigned y=0;y<16;y++) for (unsigned x=0;x<16;x++) {
                bool lit=meter_view_icons[v][y] & (0x8000u>>x);
                pixels+=lit;
                assert(panel[y0+18+y][x0+(150-width)/2+x]==(lit?ink:bg));
            }
            assert(pixels);
        }
    }
}

static void test_modes(int emit)
{
    static const char *const names[]=MODE_LABELS;
    const theme_t *th=theme_get();
    x0=y0=0; x1=320; y1=240;
    lcd_fill_rect(0,0,320,18,th->background);
    lcd_fill_rect(0,0,320,16,th->status_bar_bg);
    font_draw_string(4,2,"OpenScope",th->highlight,th->status_bar_bg,&font_small);
    font_draw_string(120,2,"METER",th->success,th->status_bar_bg,&font_small);
    mode_header(DEST_METER,names,th);
    for (unsigned i=0;i<MODE_TILE_COUNT;i++) {
        unsigned h=mode_column_height(mode_right_tile(i))==4?41:55;
        x0=mode_right_tile(i)?164:6; x1=x0+150;
        y0=44+mode_tile_row(i)*h; y1=y0+h-3;
        assert(mode_icons[i] && font_string_width(names[i],&font_medium)+22<=150);
        for (int pass=0;pass<2;pass++) {
            bool selected=(i==DEST_METER)==pass;
            mode_tile(i,names[i],selected,false,th);
            memcpy(expected,panel,sizeof panel);
            lcd_fill_rect(x0,y0,150,h-3,selected?th->status_bar_bg:th->highlight);
            mode_tile(i,names[i],selected,false,th);
            assert(!memcmp(expected,panel,sizeof panel));
            check_center(x0,y0,150,h-3,4);
        }
    }
    if (emit==1) fwrite(panel,1,sizeof panel,stdout);
    static const char *const tools[]=TOOL_LABELS;
    x0=0; y0=18; x1=320; y1=240;
    for (unsigned sel=0;sel<3;sel++) {
        tool_header(sel,!sel,th);
        for (unsigned i=0;i<3;i++) {
            if (sel && i!=sel && i!=sel-1) continue;
            tool_tile(i,tools[i],i==sel,th);
            check_center(8,48+44*i,304,38,4);
        }
        memcpy(expected,panel,sizeof panel);
        tool_header(sel,true,th);
        for (unsigned i=0;i<3;i++) tool_tile(i,tools[i],i==sel,th);
        assert(!memcmp(expected,panel,sizeof panel));
        if (emit==2 && !sel) fwrite(panel,1,sizeof panel,stdout);
    }
}

static void test_mark(int emit)
{
    x0=0; y0=18; x1=320; y1=240;
    saves=0;
    assert(battery_mark_key(BM_CANCEL,BTN_OK)==BM_DIAG);
    assert(battery_mark_key(BM_SET,BTN_MENU)==BM_DIAG);
    assert(battery_mark_key(BM_CANCEL,BTN_DOWN)==BM_SET);
    measured=0;
    assert(battery_mark_key(BM_SET,BTN_OK)==BM_INVALID && !saves);
    measured=3941;
    battery_mark_draw(BM_CANCEL,BM_DIAG,true);
    battery_mark_draw(BM_SET,BM_CANCEL,false);
    memcpy(expected,panel,sizeof panel);
    battery_mark_draw(BM_SET,BM_SET,true);
    assert(!memcmp(expected,panel,sizeof panel));
    if (emit) fwrite(panel,1,sizeof panel,stdout);
    assert(battery_mark_key(BM_SET,BTN_OK)==BM_SAVED && battery_full_mv==3941);
    battery_mark_draw(BM_SAVED,BM_SET,false);
    assert(battery_mark_key(BM_SAVED,BTN_OK)==BM_DIAG && saves==1);
    measured=3800;
    assert(battery_mark_key(BM_SET,BTN_OK)==BM_FAILED && battery_full_mv==3941);
    assert(battery_mark_key(BM_CLEAR,BTN_OK)==BM_SAVED && !battery_full_mv);
    assert(font_string_width("255%",&font_small)<=33);
    assert(menu_is_battery(IM_BATTERY) && menu_is_battery(IM_BAT_POWER));
    assert(menu_is_battery(IM_BAT_SPAN) && menu_is_battery(IM_BAT_VIEW));
    assert(!menu_is_battery(IM_TOOLSET) && !menu_is_battery(IM_CLOSED));
    const char *labels[]={"Graph span","Power mode","Full charge","View"};
    const char *values[]={"60 s","Dim + off","4.500 V","Summary","Sensors","Default"};
    for (unsigned i=0;i<4;i++) assert(font_string_width(labels[i],&font_small)<=SOFTKEY_CELL_W-5);
    for (unsigned i=0;i<6;i++) assert(font_string_width(values[i],&font_medium)<=SOFTKEY_CELL_W-5);
}

#ifdef RESIDENT
#include "settings_options.h"
volatile int8_t settings_selected,settings_depth,settings_sub_selected;
volatile startup_mode_t startup_mode=STARTUP_METER;
volatile uint8_t display_quality,display_trace,math_op;
volatile bool persist_enabled,math_enabled;
static scope_state_t state;
static scope_bars_mode_t bar_mode;
static uint32_t saved;
static bool fail_save;
guard_limits_t guard_limits={100,100};
bool guard_enabled,guard_config_fault;
audio_config_t audio_config;
const char *const cue_names[FX_COUNT]={"Key click"};
void save_audio(bool flush) {assert(flush);}
void sound_apply(int d,unsigned i,unsigned n) {assert(d==SOUND_MENU && i==0);audio_config.ui=n;}
bool rs_session_theme(void) {return false;}
scope_state_t *scope_state_get(void) {return &state;}
void startup_mode_set(startup_mode_t m) {startup_mode=m;}
void display_change_profile(void) {display_quality=!display_quality;}
scope_bars_mode_t scope_bars_mode_get(void) {return bar_mode;}
void scope_bars_mode_set(scope_bars_mode_t m) {bar_mode=m;}
void menu_apply(menu_id_t id,unsigned item,unsigned channel)
{
    assert(id==IM_PROBE && channel==1);
    state.ch2.probe=item;
}
uint32_t menu_pref_read(unsigned id) {assert(id==PREF_SCOPE);return saved;}
bool menu_pref_save(unsigned id,uint32_t v)
{
    assert(id==PREF_SCOPE && menu_valid(id,v));
    if (fail_save) return false;
    saved=v;
    return true;
}
static void test_settings(const char *emit)
{
    x0=0; y0=17; x1=320; y1=240;
    unsigned theme=theme_get_id();
    settings_edit_cancel();
    settings_depth=0;
    settings_selected=SET_THEME;
    draw_page(page_at(0),0);
    assert(settings_edit_key(BTN_OK) && choice==theme+1);
    draw_page(page_at(0),0);
    assert(settings_edit_key(BTN_DOWN) && theme_get_id()==theme);
    draw_page(page_at(0),0);
    if (!strcmp(emit,"themes")) fwrite(panel,1,sizeof panel,stdout);
    assert(settings_edit_key(BTN_MENU) && !settings_edit_open() && theme_get_id()==theme);
    assert(settings_edit_key(BTN_OK) && settings_edit_key(BTN_DOWN) && settings_edit_key(BTN_OK));
    assert(theme_get_id()==(theme+1)%THEME_COUNT);
    theme_set(theme);
    settings_depth=1;
    settings_sub_selected=4;
    state.ch2.probe=0;
    assert(settings_edit_key(BTN_OK) && settings_edit_key(BTN_UP) && settings_edit_key(BTN_OK));
    assert(state.ch2.probe==1);
    settings_depth=SOUND_MENU;settings_sub_selected=0;audio_config.ui=0;
    assert(settings_edit_key(BTN_OK) && settings_edit_key(BTN_LEFT) && choice==11);
    draw_page(page_at(SOUND_MENU),SOUND_MENU);
    assert(settings_edit_key(BTN_OK) && audio_config.ui==10);
    settings_depth=0;
    for (int i=0;i<SETTINGS_ITEM_COUNT;i++) {
        settings_selected=i;
        assert(root_setting(i).label[0]);
        if (i>SET_SAVE) assert(!root_setting(i).count);
        draw_page(page_at(0),0);
        if (i==SET_SAVE) {
            assert(panel[SET_Y+(i+1-paint.first)*SET_H+3][16]==theme_get()->grid_center);
            assert(!settings_edit_key(BTN_OK));
            settings_save_now();
            draw_page(page_at(0),0);
            assert(notice==SAVE_OK);
            if (!strcmp(emit,"prefs")) fwrite(panel,1,sizeof panel,stdout);
            state.ch2.probe=0;
            settings_menu_restore();
            assert(theme_get_id()==theme && state.ch2.probe==1);
            fail_save=true;
            settings_save_now();assert(notice==SAVE_ERROR);
            fail_save=false;
        }
    }
}
#endif

int main(int argc,char **argv)
{
    int meter=argc>1 && !strcmp(argv[1],"meter");
    int modes=argc>1 && !strcmp(argv[1],"modes");
    if (argc>1 && !strcmp(argv[1],"tools")) modes=2;
    int mark=argc>1 && !strcmp(argv[1],"mark");
    for (unsigned theme=0;theme<THEME_COUNT;theme++) {
        theme_set(theme);
        test_mark(mark);
        test_picker(meter);
        test_modes(modes);
#ifdef RESIDENT
        test_settings(argc>1?argv[1]:"");
#endif
        memset(panel,0,sizeof panel);
        x0=32; y0=59; x1=288; y1=181;
        const unsigned steps[]={1,2,1,3,53,102,103,1};
        unsigned last=0;
        for (unsigned i=0;i<sizeof steps/sizeof *steps;i++) {
            unsigned v=steps[i];
            writes=0;
            power_dialog_draw(v,last);
            if (v>=3 && last>=3) assert(writes==600);
            assert(panel[127][49]==(v==2?theme_get()->background:theme_get()->highlight));
            assert(panel[127][165]==(v==2?theme_get()->highlight:theme_get()->background));
            check_center(48,126,108,38,1);
            check_center(164,126,108,38,1);
            memcpy(expected,panel,sizeof panel);
            memset(panel,0,sizeof panel);
            power_dialog_draw(v,0);
            assert(!memcmp(expected,panel,sizeof panel));
            if (argc>1 && !meter && !mark && !modes && !strcmp(argv[1],"power") && (i<2 || v==53)) fwrite(panel,1,sizeof panel,stdout);
            last=v;
        }
    }
    if (argc==1) puts("Power dialog, mode and meter pickers: alignment, themes and incremental hold bar passed");
}
