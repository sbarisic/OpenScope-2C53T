/* Same list, action divider and value popup as the instrument. */
#include "settings_list.h"
#include "menu_prefs.h"

#ifdef RS3
#include "rs3_system.h"
#define SYSTEM_ROW RADIO_SYSTEM,
#else
#define SYSTEM_ROW
#endif
enum { RADIO_RANGE, RADIO_SNAP, RADIO_FILTER, RADIO_VOLUME, SYSTEM_ROW RADIO_SAVE, RADIO_INFO, RADIO_ROWS };
static settings_paint_t radio_list;
static setting_row_t radio_row(unsigned i)
{
    static const char *const ranges[]={"0","1","2","3","4","5","6","7","8","9"};
    static const char *const enabled[]={"Off","On"};
    static const char *const levels[]={"Mute","1","2","3","4","5","6","7","8","9","10"};
    switch(i) {
    case RADIO_RANGE: return SET_OPTIONS("CH1 range",ranges,range);
    case RADIO_SNAP: return SET_OPTIONS("Peak snap",enabled,snap);
    case RADIO_FILTER: return SET_OPTIONS("AM filter",filters,filter);
    case RADIO_VOLUME: return SET_OPTIONS("Volume",levels,volume);
#ifdef RS3
    case RADIO_SYSTEM: return SET_LINK("System settings",">");
#endif
    case RADIO_SAVE: return SET_LINK("Save","");
    default: return SET_LINK("Diagnostics",">");
    }
}
static void radio_preferences_load(void)
{
#ifdef RESIDENT
    uint32_t v=menu_pref_read(PREF_RADIO);
    if(menu_valid(PREF_RADIO,v)) {
        range=v&15; snap=(v>>4)&1; filter=(v>>5)&3; volume=v>>7;
    }
#endif
}
static void radio_settings_key(unsigned key,int dy)
{
    setting_row_t r=radio_row(pref_row);
    pref_notice=SAVE_NONE;
    if(details) {
        if(key==BTN_MENU || key==BTN_OK) {details=false; redraw=true;}
    } else if(pref_choice) {
        int n=settings_pick(&pref_choice,r.count,key);
        if(n<0) return;
        switch(pref_row) {
        case RADIO_RANGE: range=n;done=false;break;
        case RADIO_SNAP: snap=n;break;
        case RADIO_FILTER: filter=n;break;
        case RADIO_VOLUME: volume=n;break;
        }
    } else if(key==BTN_MENU) view(HOME);
    else if(dy) pref_row=(pref_row+RADIO_ROWS-dy)%RADIO_ROWS;
    else if(key==BTN_OK) {
        if(r.count) pref_choice=r.current+1;
#ifdef RS3
        else if(pref_row==RADIO_SYSTEM) system_open();
#endif
        else if(pref_row==RADIO_INFO) {details=true;redraw=true;}
        else {
            bool ok=false;
#ifdef RESIDENT
            ok=menu_pref_save(PREF_RADIO,range|(snap<<4)|(filter<<5)|(volume<<7));
#endif
            pref_notice=ok?SAVE_OK:SAVE_ERROR;
        }
    }
}
