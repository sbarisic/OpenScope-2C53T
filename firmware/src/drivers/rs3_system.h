#pragma once
#include "lcd.h"
#include "audio_service.h"
#include "settings_list.h"
#include "battery.h"
#include "buzzer_pwm.h"
typedef struct {
    settings_paint_t paint;
    uint8_t open,row,popup,notice,level,alerts,original;
} rs_system_t;
extern rs_system_t sys_panel;
bool rs_save_global(unsigned level,unsigned alerts);
void rs_panel_open(rs_system_t *,unsigned,unsigned);
int rs_panel_key(rs_system_t *,unsigned);
void rs_panel_draw(rs_system_t *,unsigned,unsigned);
int rs_mix(int,int);
static inline void rs_key_sound(unsigned k)
{
    unsigned v=sys_panel.open?sys_panel.level:audio_config.ui;
    unsigned fx=k==BTN_OK?FX_ACCEPT:k==BTN_MENU?FX_BACK:FX_CLICK;
    if(v && (audio_config.enabled&(1u<<fx)))
        buzzer_clip(fx==FX_ACCEPT?1700:2200,fx==FX_CLICK?1400:2000,fx==FX_CLICK?12:34,v);
}
static inline void system_open(void)
{
    rs_panel_open(&sys_panel,audio_config.ui,audio_config.alerts);
}
static inline void system_key(unsigned key)
{
    if(rs_panel_key(&sys_panel,key)) {
        bool ok=rs_save_global(sys_panel.level,sys_panel.alerts);
        sys_panel.notice=ok?SAVE_OK:SAVE_ERROR;
        if(ok) sys_panel.original=theme_get_id();
    }
}
static inline void system_draw(void)
{
    rs_panel_draw(&sys_panel,battery_info().pct,battery_runtime().minutes);
}
