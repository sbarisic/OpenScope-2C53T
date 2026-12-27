#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "power_dialog.h"
#include "meter_picker.h"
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
            picker_tile(x0,y0,150,24,m,NULL,selected,false,th);
            assert(panel[y0][x0]==(selected?th->highlight:th->status_bar_bg));
            check_center(x0,y0,150,24,3);
            check_center(x0+(150-width)/2+22,y0,width-22,24,4);
        }
    }
    if (emit) fwrite(panel,1,sizeof panel,stdout);
    x0=6; y0=44; x1=x0+150; y1=y0+52;
    picker_tile(x0,y0,150,52,0,"Graph",true,false,th);
    check_center(x0,y0,150,52,4);
    picker_tile(x0,y0,150,52,0,"Fuse (DC V only)",false,true,th);
    check_center(x0,y0,150,52,4);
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
    assert(font_string_width("MENU Back  SELECT Power  > Reset",&font_small)<=216);
}

int main(int argc,char **argv)
{
    int meter=argc>1 && !strcmp(argv[1],"meter");
    int mark=argc>1 && !strcmp(argv[1],"mark");
    for (unsigned theme=0;theme<THEME_COUNT;theme++) {
        theme_set(theme);
        test_mark(mark);
        test_picker(meter);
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
            if (argc>1 && !meter && !mark && (i<2 || v==53)) fwrite(panel,1,sizeof panel,stdout);
            last=v;
        }
    }
    if (argc==1) puts("Power dialog and meter picker: alignment, themes and incremental hold bar passed");
}
