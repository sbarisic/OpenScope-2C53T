/* OpenScope rows. Keep ordering in the SET_* enum, including optional builds. */
#pragma once
#include "settings_list.h"
#include "auto_off.h"
#include "scope_state.h"
#include "scope_layout.h"
#include "presenter.h"
#include "audio_ui.h"

static setting_row_t root_setting(unsigned i)
{
    static const char *const times[]={"Off","5 min","10 min","15 min","30 min","60 min"};
    static const char *const themes[]={"Dark Blue","Classic Green","High Contrast","Night Red"};
    static const char *const boot[]={"Scope","Meter"};
    switch (i) {
#ifdef RS3_SCOPE
    case SET_GLOBAL: return SET_LINK("System settings",">");
#endif
    case SET_OSC: return SET_LINK("Oscilloscope",">");
    case SET_SOUND: return SET_LINK("Sound and light",">");
    case SET_SHUTDOWN: return SET_OPTIONS("Auto shutdown",times,auto_off_index());
    case SET_THEME: return SET_OPTIONS("Display mode",themes,theme_get_id());
    case SET_MATH: return SET_LINK("Math and persistence",">");
    case SET_STARTUP: return SET_OPTIONS("Startup on boot",boot,startup_mode);
#ifdef DISPLAY_PIPELINE
    case SET_RENDER: {
        static const char *const render[]={"Performance","Quality"};
        return SET_OPTIONS("Rendering",render,display_quality);
    }
#endif
#ifdef CH1_STREAM
    case SET_INTERLOCK: return SET_LINK("Voltage interlock",">");
    case SET_CHARGED: return SET_LINK("Battery gauge",">");
    case SET_STREAM: return SET_LINK("USB Streaming",">");
#ifdef CAN_LISTEN
    case SET_CAN: return SET_LINK("CAN Monitor",">");
#endif
#endif
    case SET_SAVE: return SET_LINK("Save","");
    case SET_COMPONENT: return SET_LINK("Component tester",">");
    case SET_BODE: return SET_LINK("Bode plot",">");
    case SET_FLIGHT: return SET_LINK("Pulse Flight",">");
    case SET_TEAPOT: return SET_LINK("Utah Teapot",">");
    case SET_ABOUT: return SET_LINK("About",">");
    case SET_SPI: return SET_LINK("FPGA SPI scanner",">");
    case SET_UPDATE: return SET_LINK("Firmware update","DFU");
    case SET_RESET: return SET_LINK("Factory reset","n/a");
    default: return SET_LINK("","");
    }
}


#include "settings_store.h"
#include "instrument_menu.h"
#include "meter_interlock.h"
#include "menu_prefs.h"
#ifdef RESIDENT
#include "resident.h"
#endif

static settings_paint_t paint;
static volatile uint8_t choice,notice,revision;
#ifdef DISPLAY_PIPELINE
static bool stream_valid;
void settings_display_invalidate(void) { paint.title=NULL; stream_valid=false; }
#endif

static const char *const toggle[]={"Off","On"};
static const char *const math_names[]={"Off","A + B","A - B","A x B","-A","-B"};
static setting_row_t math_setting(unsigned i)
{
    if (!i) return SET_OPTIONS("Math channel",math_names,math_enabled?math_op+1:0);
    if (i==2) return SET_LINK("Back","<");
#ifdef DISPLAY_PIPELINE
    static const char *const traces[]={"Normal","Persistence","Envelope"};
    return SET_OPTIONS("Trace",traces,display_trace);
#else
    return SET_LINK("Persistence",toggle[persist_enabled]);
#endif
}

static setting_row_t osc_setting(unsigned i)
{
    const scope_state_t *ss=scope_state_get();
    static const char *const coupling[]={"DC","AC"}, *const probes[]={"1X","10X"};
    static const char *const modes[]={"Auto","Normal","Single"}, *const edges[]={"Rising","Falling"};
    static const char *const bars[]={"Always","Auto-hide","Off"};
    switch (i) {
    case 0: return SET_OPTIONS("CH1 coupling",coupling,ss->ch1.coupling);
    case 1: return SET_OPTIONS("CH1 probe",probes,ss->ch1.probe);
    case 2: return SET_LINK("CH1 20M limit","n/a");
    case 3: return SET_OPTIONS("CH2 coupling",coupling,ss->ch2.coupling);
    case 4: return SET_OPTIONS("CH2 probe",probes,ss->ch2.probe);
    case 5: return SET_LINK("CH2 20M limit","n/a");
    case 6: return SET_OPTIONS("Trigger mode",modes,ss->trigger.mode);
    case 7: return SET_OPTIONS("Trigger edge",edges,ss->trigger.edge);
    default: return SET_OPTIONS("Softkeys",bars,scope_bars_mode_get());
    }
}

static setting_row_t sound_setting(unsigned i)
{
    static const char *const volume[]={"Muted","10%","20%","30%","40%","50%","60%","70%","80%","90%","100%"};
    switch (i) {
    case 0: return SET_OPTIONS("Interface",volume,audio_config.ui);
    case 1: return SET_OPTIONS("Alerts / pitch",volume,audio_config.alerts);
    case 2: return SET_OPTIONS("Continuity",volume,audio_config.contact);
    case 3: return SET_LINK("Effects",">");
    default: return SET_LINK("Preview",">");
    }
}
static setting_row_t effect_setting(unsigned i)
{
    return SET_OPTIONS(cue_names[i],toggle,(audio_config.enabled>>i)&1);
}
static setting_row_t preview_setting(unsigned i)
{
    bool audible=i<FX_BATTERY?audio_config.ui:i==FX_CONTACT?audio_config.contact:audio_config.alerts;
    return SET_LINK(cue_names[i],audible?"Play":"Muted");
}
#ifdef CH1_STREAM
static setting_row_t guard_setting(unsigned i)
{
    static const char *const limits[]={"10 mV","20 mV","30 mV","40 mV","50 mV",
                                       "60 mV","70 mV","80 mV","90 mV","100 mV"};
    if (guard_config_fault) return SET_LINK(i==0?"Auto checks":i==1?"DC limit":i==2?"AC limit":"Reset limits","Fault");
    if (!i) return SET_OPTIONS("Auto checks",toggle,guard_enabled);
    if (i==3) return SET_LINK("Reset limits","100 mV");
    return SET_OPTIONS(i==1?"DC limit":"AC limit",limits,((i==1?guard_limits.dc:guard_limits.ac)-GI_MIN)/GI_STEP);
}
#endif
typedef struct {const char *title; setting_fn get; unsigned count;} page_t;
static const page_t pages[]={
    [0]={"Settings",root_setting,SETTINGS_ITEM_COUNT},
    [1]={"Oscilloscope",osc_setting,SETTINGS_OSC_ITEM_COUNT},
    [3]={"Math and persistence",math_setting,3},
    [SOUND_MENU]={"Sound and light",sound_setting,5},
    [SOUND_EFFECTS]={"Effects",effect_setting,FX_SPAN},
    [SOUND_PREVIEW]={"Preview",preview_setting,FX_COUNT},
#ifdef CH1_STREAM
    [INTERLOCK_MENU]={"Voltage interlock",guard_setting,4},
#endif
};
static const page_t *page_at(unsigned d)
{
    return d<sizeof pages/sizeof *pages && pages[d].get ? &pages[d]:NULL;
}
static void set_math(unsigned n)
{
    math_enabled=n!=0;
    math_op=n?n-1:0;
}
#ifdef DISPLAY_PIPELINE
static void set_trace(unsigned n)
{
    display_trace=n;
    persist_enabled=n==TRACE_PERSIST;
}
#endif

void settings_menu_restore(void)
{
#ifdef RESIDENT
    uint32_t v=menu_pref_read(PREF_SCOPE);
    if (!menu_valid(PREF_SCOPE,v)) return;
    if (!rs_session_theme()) theme_set(v&3);
    auto_off_set_mins(auto_off_option((v>>2)&7));
    scope_bars_mode_set((v>>5)&3);
    set_math((v>>7)&7);
#ifdef DISPLAY_PIPELINE
    set_trace((v>>10)&3);
#else
    persist_enabled=((v>>10)&3)==1;
#endif
    /* The acquisition task applies both relays when entering scope. */
    scope_state_t *s=scope_state_get();
    s->ch1.coupling=(v>>12)&1;
    s->ch1.probe=(v>>13)&1;
    s->ch2.coupling=(v>>14)&1;
    s->ch2.probe=(v>>15)&1;
    s->trigger.mode=(v>>16)&3;
    s->trigger.edge=(v>>18)&1;
#endif
}

void settings_save_now(void)
{
    save_audio(true);
#ifdef RESIDENT
    const scope_state_t *s=scope_state_get();
#ifdef DISPLAY_PIPELINE
    unsigned trace=display_trace;
#else
    unsigned trace=persist_enabled;
#endif
    uint32_t v=theme_get_id() | (auto_off_index()<<2) | (scope_bars_mode_get()<<5) |
        ((math_enabled?math_op+1:0)<<7) | (trace<<10) |
        (s->ch1.coupling<<12) | (s->ch1.probe<<13) |
        (s->ch2.coupling<<14) | (s->ch2.probe<<15) |
        (s->trigger.mode<<16) | (s->trigger.edge<<18);
    bool ok=s->ch1.coupling<=COUPLING_AC && s->ch2.coupling<=COUPLING_AC && menu_pref_save(PREF_SCOPE,v);
#else
    bool ok=settings_store_get_status()->storage_bound && settings_store_flush(0);
#endif
    notice=ok?SAVE_OK:SAVE_ERROR;
}

static void apply_setting(unsigned d,unsigned row,unsigned n)
{
    if (d==0) {
        switch (row) {
        case SET_SHUTDOWN: auto_off_set_mins(auto_off_option(n)); break;
        case SET_THEME: theme_set(n); break;
        case SET_STARTUP: startup_mode_set(n); break;
#ifdef DISPLAY_PIPELINE
        case SET_RENDER: display_change_profile(); break;
#endif
        }
    } else if (d==1) {
        scope_state_t *ss=scope_state_get();
        switch (row) {
        case 0: case 3: menu_apply(IM_COUPLING,n,row==3); break;
        case 1: case 4: menu_apply(IM_PROBE,n,row==4); break;
        case 6: ss->trigger.mode=n; break;
        case 7: ss->trigger.edge=n; break;
        case 8: scope_bars_mode_set(n); break;
        }
    } else if (d==3) {
        if (!row) set_math(n);
#ifdef DISPLAY_PIPELINE
        else set_trace(n);
#endif
    } else sound_apply(d,row,n);
}

#ifdef RS3_SCOPE
#include "rs3_system.h"
#endif
void settings_edit_cancel(void) {
#ifdef RS3_SCOPE
    if(sys_panel.open) {theme_set(sys_panel.original);sys_panel.open=0;}
#endif
    choice=notice=0; ++revision;
}
bool settings_edit_open(void) {return choice!=0;}
bool settings_edit_key(button_id_t key)
{
#ifdef RS3_SCOPE
    if(sys_panel.open) {
        if(key==BTN_POWER) return false;
        system_key(key);
        ++revision;
        return true;
    }
    if(!settings_depth && settings_selected==SET_GLOBAL && key==BTN_OK && !choice) {
        system_open();
        return true;
    }
#endif
    unsigned d=settings_depth,row=d?settings_sub_selected:settings_selected;
    const page_t *p=page_at(d);
    if (!p || row>=p->count) {settings_edit_cancel();return false;}
    if (key==BTN_POWER) return false;
    notice=SAVE_NONE;
    if (!choice && key!=BTN_OK) return false;
    setting_row_t item=p->get(row);
    if (!choice) {
        if (!item.count) {++revision;return false;}
        choice=item.current<item.count?item.current+1:1;
    } else {
        int n=settings_pick(&choice,item.count,key);
        if (n>=0 && n!=item.current) {
            apply_setting(d,row,n);
            ++revision;
        }
    }
    return true;
}

static void draw_page(const page_t *page,unsigned depth)
{
    static uint8_t last;
    uint8_t rev=revision, cursor=choice;
#ifndef DISPLAY_PIPELINE
    paint.title=NULL;
#endif
    if (last!=rev) paint.title=NULL;
    last=rev;
    settings_list(&paint,page->title,page->get,page->count,
                  depth?settings_sub_selected:settings_selected,depth?SET_NO_SAVE:SET_SAVE,cursor,notice);
#ifdef CH1_STREAM
    if (depth==INTERLOCK_MENU && !cursor) {
        const theme_t *t=theme_get();
        font_draw_string_center(160,150,"On blocks non-voltage modes",t->warning,t->background,&font_small);
        font_draw_string_center(160,168,"Off skips voltage tests",t->warning,t->background,&font_small);
    }
#endif
}
