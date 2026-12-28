#include <stdint.h>
#include "resident.h"
#include "battery_runtime.h"
#include "boot_asset.h"
#include "rs3_services.h"

/* Hardware-specific LCD transfer functions live in the active app. Four
 * tail calls avoid coupling the library to a particular DMA/shadow layout.
 * The manager never calls this code and never needs this RAM. */
#ifdef RS3_LIBRARY
__asm__(".syntax unified\n.thumb\n.section .directory,\"a\"\n"
        ".word 0x3352534f,0x2c53,3,5,0x100,0x08080000\n.space 104\n"
        ".word 0x3342494c,0x100,15,128\n"
#define RS_API(fn) ".word " #fn "\n"
#include "rs3_exports.def"
#undef RS_API
        ".previous\n");
#define CALLBACK(fn,off) __asm__(".syntax unified\n.thumb\n.section .text." #fn ",\"ax\"\n.global " #fn "\n.thumb_func\n" #fn ":\nldr r12,=0x200379c0\nldr.w pc,[r12,#" #off "]\n.ltorg\n.previous\n")
CALLBACK(lcd_blit_rect,0);
CALLBACK(lcd_fill_rect,4);
CALLBACK(lcd_set_pixel,8);
CALLBACK(lcd_shadow_pixel,12);
CALLBACK(snprintf,16);
void rs_filter(battery_filter_t *state, battery_window_t *block, unsigned pins, unsigned usb)
{
    battery_filter(state,block,pins,usb);
}
battery_runtime_t rs_runtime(battery_trend_t *trend,const battery_info_t *info,
                             unsigned profile,unsigned periods)
{
    return runtime_step(trend,info,profile,periods);
}
int rs_common(const char *line)
{
    static const char *const names[]={"sys info","sys battery","sys menu","sys back",
        "sys up","sys down","sys left","sys right","sys ok","sys screen",
        "sys scope","sys sdr","sys can","sys service","sys settings"};
    for (unsigned i=0;i<sizeof names/sizeof names[0];++i)
        if (!strcmp(line,names[i])) return (int)i;
    return -1;
}
#else
#include "lcd.h"
#include <string.h>
#include <stdio.h>
extern uint16_t lcd_shadow_pixel(uint16_t,uint16_t);
__asm__(".syntax unified\n.thumb\n.set slot,144\n"
#define RS_API(fn) ".section .text." #fn ",\"ax\"\n.global " #fn "\n.thumb_func\n" #fn ":\nldr r12,=0x08080000\nldr.w pc,[r12,#slot]\n.ltorg\n.set slot,slot+4\n.previous\n"
#include "rs3_exports.def"
#undef RS_API
        ".global font_unit,font_huge,font_xlarge\n.set font_xlarge,0x080802c0\n"
        ".set font_huge,0x080802e0\n.set font_unit,0x08080300\n"
        ".global font_small,font_medium,font_large,font_ascii_map\n"
        ".set font_small,0x08080200\n.set font_medium,0x08080220\n"
        ".set font_large,0x08080240\n.set font_ascii_map,0x08080260\n");
void rs_bind(void)
{
    uintptr_t *ctx=(void*)RS_STACK;
    memset(ctx,0,1024);
    ctx[0]=(uintptr_t)lcd_blit_rect;
    ctx[1]=(uintptr_t)lcd_fill_rect;
    ctx[2]=(uintptr_t)lcd_set_pixel;
    ctx[3]=(uintptr_t)lcd_shadow_pixel;
    ctx[4]=(uintptr_t)snprintf;
}
#endif
#ifdef RS3_LIBRARY
#include "lcd.h"
#include "rs3_system.h"
static rs_system_t *panel;
static setting_row_t global_row(unsigned i)
{
    static const char *const themes[]={"Dark Blue","Classic Green","High Contrast","Night Red"};
    static const char *const levels[]={"Mute","1","2","3","4","5","6","7","8","9","10"};
    switch(i) {
    case 0: return SET_OPTIONS("Display mode",themes,theme_get_id());
    case 1: return SET_OPTIONS("Key volume",levels,panel->level);
    case 2: return SET_OPTIONS("Alert volume",levels,panel->alerts);
    case 3: return SET_LINK("Save","");
    default: return SET_LINK("Back",">");
    }
}
void rs_panel_open(rs_system_t *p,unsigned ui,unsigned alerts)
{
    *p=(rs_system_t){.open=1,.level=ui,.alerts=alerts,.original=theme_get_id()};
}
int rs_panel_key(rs_system_t *p,unsigned k)
{
    if(!p->open) return 0;
    panel=p;
    setting_row_t r=global_row(p->row);
    p->notice=SAVE_NONE;
    if(p->popup) {
        int n=settings_pick(&p->popup,r.count,k);
        if(n>=0) {
            if(p->row==0) theme_set(n);
            if(p->row==1) p->level=n;
            if(p->row==2) p->alerts=n;
        }
    } else if(k==BTN_MENU || (k==BTN_OK && p->row==4)) {
        theme_set(p->original);
        p->open=0;
    } else if(k==BTN_UP || k==BTN_DOWN) p->row=(p->row+(k==BTN_UP?4:1))%5;
    else if(k==BTN_OK) {
        if(p->row==3) return 1;
        p->popup=r.current+1;
    }
    return 0;
}
void rs_panel_draw(rs_system_t *p,unsigned pct,unsigned minutes)
{
    panel=p;
    settings_list(&p->paint,"System settings",global_row,5,p->row,3,p->popup,p->notice);
    if(p->popup) return;
    char line[48];
    if(minutes && minutes<6000) snprintf(line,sizeof line,"Battery   %u%%   %uh %02umin",pct,minutes/60,minutes%60);
    else snprintf(line,sizeof line,"Battery   %u%%",pct);
    const theme_t *t=theme_get();
    font_draw_string_box(12,178,296,line,t->highlight,t->background,&font_medium,FONT_ALIGN_CENTER);
}
int rs_mix(int sample,int effect)
{
    int v=sample+effect;
    return v<0?0:v>255?255:v;
}
#else
#include "rs3_system.h"
rs_system_t sys_panel;
#endif
