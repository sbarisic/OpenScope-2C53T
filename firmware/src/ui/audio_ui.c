#include "audio_ui.h"
#include "meter_interlock.h"
#include "theme.h"
#include "lcd.h"
#include "font.h"
#include "fmt_float.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

bool audio_dirty;
uint32_t audio_edited;
static void changed(void)
{
    audio_edited=xTaskGetTickCount();
    audio_dirty=true;
}
static unsigned wrap(int v,int n) { return (v+n)%n; }
static const char *on(bool yes) { return yes?"On":"Off"; }
static unsigned level(unsigned row)
{
    return row==0 ? audio_config.ui : row==1 ? audio_config.alerts : audio_config.contact;
}
static unsigned rows(int depth)
{
    return depth==SOUND_MENU ? 5 : depth==SOUND_EFFECTS ? FX_SPAN : FX_COUNT;
}
static void heading(const char *title,const char *help)
{
    const theme_t *t=theme_get();
    lcd_fill_rect(0,18,320,190,t->background);
    font_draw_string_center(160,21,title,t->highlight,t->background,&font_medium);
    font_draw_string_center(160,192,help,t->text_secondary,t->background,&font_small);
}
static void row(unsigned y,bool selected,const char *name,const char *value)
{
    const theme_t *t=theme_get();
    uint16_t bg=selected?t->menu_selected_bg:t->background;
    lcd_fill_rect(5,y,310,21,bg);
    font_draw_string(14,y+2,name,t->text_primary,bg,&font_medium);
    font_draw_string_right(304,y+2,value,t->highlight,bg,&font_medium);
}
#ifdef CH1_STREAM
void guard_settings_draw(void)
{
    char v[20];
    heading("Voltage Interlock","Left/Right adjust   MENU back");
    for (int i=0;i<2;i++) {
        snprintf(v,sizeof v,"%u mV",i ? guard_limits.ac : guard_limits.dc);
        row(72+26*i,settings_sub_selected==i+1,i?"AC limit":"DC limit",v);
    }
    row(46,settings_sub_selected==0,"Auto checks (OK)",guard_config_fault?"Fault":guard_enabled?"On":"Off");
    row(124,settings_sub_selected==3,"Reset limits","100 mV");
    row(145,false,"On blocks","non-voltage");
    row(166,false,"Off skips","voltage tests");
}
static bool guard_settings_key(button_id_t b)
{
    int sel=settings_sub_selected;
    if (b==BTN_MENU) {settings_depth=0; save_audio(true);}
    else if (b==BTN_UP || b==BTN_DOWN) settings_sub_selected=wrap(sel+(b==BTN_UP?-1:1),4);
    else if (b==BTN_OK && sel==0 && !guard_config_fault) {
        guard_policy(!guard_enabled); changed(); save_audio(true);
    } else if (b==BTN_OK && sel==3) {
        guard_limits=(guard_limits_t){GI_DEFAULT,GI_DEFAULT}; changed();
    } else if (sel>=1 && sel<=2 && (b==BTN_LEFT || b==BTN_RIGHT)) {
        uint16_t *value=sel==2 ? &guard_limits.ac : &guard_limits.dc;
        int n=*value+(b==BTN_LEFT?-GI_STEP:GI_STEP);
        if (n>=GI_MIN && n<=GI_MAX) {*value=n;changed();}
    }
    return true;
}
#endif
bool sound_key(button_id_t b)
{
    int d=settings_depth;
#ifdef CH1_STREAM
    if (d==INTERLOCK_MENU && b!=BTN_POWER) return guard_settings_key(b);
#endif
    if (d<SOUND_MENU || d>SOUND_PREVIEW || b==BTN_POWER) return false;
    int i=settings_sub_selected;
    audio_cancel_preview();
    if (b==BTN_MENU) {
        settings_depth=d==SOUND_MENU ? 0 : SOUND_MENU;
        settings_sub_selected=d==SOUND_PREVIEW ? 4 : d==SOUND_EFFECTS ? 3 : 0;
    } else if (b==BTN_UP || b==BTN_DOWN) {
        settings_sub_selected=wrap(i+(b==BTN_UP?-1:1),rows(d));
    } else if (b==BTN_OK && d==SOUND_PREVIEW) {
        audio_preview(i);
    } else if (b==BTN_OK && d==SOUND_EFFECTS) {
        audio_config.enabled^=1u<<i;
        changed();
    } else if (d==SOUND_MENU) {
        if (i<3 && (b==BTN_RIGHT || b==BTN_LEFT)) {
            uint8_t *v=i==0?&audio_config.ui:i==1?&audio_config.alerts:&audio_config.contact;
            if ((b==BTN_LEFT && *v) || (b==BTN_RIGHT && *v<10)) {
                *v+=b==BTN_LEFT?-1:1;
                changed();
            }
        } else if (b==BTN_OK) {
            if (i<3) audio_preview(i==0?FX_ACCEPT:i==1?FX_PEAK:FX_CONTACT);
            else {
                settings_depth=i==3?SOUND_EFFECTS:SOUND_PREVIEW;
                settings_sub_selected=0;
            }
        }
    }
    return true;
}
void sound_draw(void)
{
    static const char *const labels[]={"Interface","Alerts / pitch","Continuity","Effects","Preview"};
    int d=settings_depth;
    unsigned sel=settings_sub_selected;
    heading(d==SOUND_MENU?"Sound and Light":d==SOUND_EFFECTS?"Effects":"Preview",
            d==SOUND_MENU?"Left/Right volume   OK test/open":
            d==SOUND_PREVIEW?"OK play   MENU stop/back":"OK toggle   MENU back");
    unsigned first=sel>6?sel-6:0;
    for (unsigned i=first;i<first+7 && i<rows(d);i++) {
        char txt[12];
        const char *v;
        if (d==SOUND_MENU) {
            snprintf(txt,sizeof txt,"%u%%",level(i)*10);
            v=i>=3?">":level(i)?txt:"Muted";
        } else if (d==SOUND_EFFECTS) v=on(audio_config.enabled&(1u<<i));
        else v=!(i<FX_BATTERY?audio_config.ui:i==FX_CONTACT?audio_config.contact:audio_config.alerts)
                    ?"Muted":"Play";
        row(42+(i-first)*21,i==sel,d==SOUND_MENU?labels[i]:cue_names[i],v);
    }
}

static const char *span_name(unsigned m,unsigned i)
{
    static const char *const v[]={"2 V","5 V","12 V","24 V"};
    static const char *const r[]={"Log","10 Ohm","100 Ohm","1 kOhm","10 kOhm","100 kOhm","1 MOhm"};
    return m==6?r[i]:v[i];
}
void monitor_span(char *b,uint8_t n)
{
    unsigned m=meter_submode;
    snprintf(b,n,"%s",span_name(m,audio_mode(m)->span));
}
static monitor_config_t draft;
static unsigned selected, step;
static volatile int editing=-1;
static const float steps[]={.001f,.01f,.1f,1,10,100,1000,10000,100000,1000000};
void monitor_edit(void)
{
    unsigned m=meter_submode;
    if (!audio_supported(m)) return;
    draft=*audio_mode(m);
    selected=0;
    step=m==6?3:2;
    editing=m;
}
bool monitor_editing(void) { return editing>=0 && editing==meter_submode && meter_layout==METER_LAYOUT_AUDIO; }
void monitor_cancel(void) { editing=-1; }
bool monitor_key(button_id_t b)
{
    if (!monitor_editing() || b==BTN_POWER) return false;
    unsigned m=editing;
    int dir=b==BTN_LEFT?-1:1;
    if (b==BTN_MENU) monitor_cancel();
    else if (b==BTN_OK) {
        if (draft.low>=draft.high) {
            scope_show_popup("Low must be below High");
            return true;
        }
        if (memcmp(&draft,audio_mode(m),sizeof draft)) {
            taskENTER_CRITICAL();
            *audio_mode(m)=draft;
            audio_reconfigure();
            taskEXIT_CRITICAL();
            changed();
        }
        monitor_cancel();
    } else if (b==BTN_UP || b==BTN_DOWN) selected=wrap(selected+(b==BTN_UP?-1:1),10);
    else if (b==BTN_LEFT || b==BTN_RIGHT) {
        switch (selected) {
        case 0: draft.span=wrap(draft.span+dir,m==6?7:4); break;
        case 1: draft.features^=PITCH; break;
        case 2: draft.features^=LOW_ALARM; break;
        case 4: draft.features^=HIGH_ALARM; break;
        case 3: case 5: {
            float *x=selected==3?&draft.low:&draft.high;
            *x=fminf(m==6?1e8f:1000,fmaxf(m?0:-1000,*x+dir*steps[step]));
            break;
        }
        case 6: step=wrap(step+dir,m==6?10:4); break;
        case 7: draft.repeat=wrap(draft.repeat+dir,4); break;
        case 8: draft.features^=PEAK_ALERT; break;
        case 9: draft.sensitivity=wrap(draft.sensitivity+dir,5); break;
        }
    }
    return true;
}
static void number(char *s,float x,unsigned m)
{
    char v[20];
    fmt_float(v,sizeof v,x,fabsf(x)>100000?0:3);
    snprintf(s,32,"%s %s",v,m==6?"Ohm":"V");
}
static void draw_editor(unsigned m)
{
    static const char *const labels[]={"Pitch span","Pitch","Low alarm","Low limit","High alarm",
        "High limit","Adjust by","Repeat","New peak","Sensitivity"};
    static const char *const repeat[]={"Once","1 second","5 seconds","Continuous"};
    static const char *const percent[]={"0.1%","0.5%","1%","5%","10%"};
    unsigned sel=selected, first=sel>5?sel-5:0;
    monitor_config_t p=draft;
    heading("Audio options","Left/Right edit   OK save   MENU cancel");
    const char *v[]={span_name(m,p.span),on(p.features&PITCH),on(p.features&LOW_ALARM),
        NULL,on(p.features&HIGH_ALARM),NULL,NULL,repeat[p.repeat],
        on(p.features&PEAK_ALERT),percent[p.sensitivity]};
    for (unsigned i=first;i<first+6 && i<10;i++) {
        char text[32];
        if (!v[i]) number(text,i==3?p.low:i==5?p.high:steps[step],m);
        row(46+(i-first)*24,i==sel,labels[i],v[i]?v[i]:text);
    }
}
void monitor_draw(unsigned m,const char *value,const char *unit,bool repaint)
{
    static char last[6][48];
    static bool editor;
    if (monitor_editing() && editing==(int)m) {
        /* Meter reports continue behind this page. Only paint changed
         * controls, or redraw after an overlay invalidates our pixels. */
        static monitor_config_t prior;
        static unsigned old_row,old_step;
        if (editor && !repaint && selected==old_row && step==old_step &&
            !memcmp(&prior,&draft,sizeof draft)) return;
        old_row=selected;
        old_step=step;
        prior=draft;
        draw_editor(m);
        editor=true;
        return;
    }
    const theme_t *t=theme_get();
    if (editor) {
        editor=false;
        repaint=true;
        lcd_fill_rect(0,18,320,191,t->background);
    }
    monitor_config_t p=*audio_mode(m);
    audio_status_t s=audio_status();
    char line[48],num[32];
    for (unsigned i=0;i<6;i++) {
        const font_t *f=i==1?&font_large:&font_medium;
        switch (i) {
        case 0: snprintf(line,sizeof line,"%s   /   AUDIO     %s",m==6?"Resistance":m?"AC V":"DC V",span_name(m,p.span)); break;
        case 1: snprintf(line,sizeof line,"%s %s",value,unit?unit:""); break;
        case 2:
            if (s.valid && s.hz && !meter_hold_is_on() && audio_config.alerts)
                snprintf(line,sizeof line,"%u Hz    %s",s.hz,s.negative?"Negative / pulse":"Steady");
            else snprintf(line,sizeof line,"%s",meter_hold_is_on()?"HOLD / muted":
                !audio_config.alerts?"Muted":!s.valid?"No signal / muted":
                s.above?"Above pitch span":!(p.features&PITCH)?"Pitch off":"Zero / silent");
            break;
        case 3: snprintf(line,sizeof line,"Low %s     High %s     Peak %s",
                     on(p.features&LOW_ALARM),on(p.features&HIGH_ALARM),on(p.features&PEAK_ALERT)); break;
        case 4: number(num,s.alarm?s.trip:s.peak,m);
            snprintf(line,sizeof line,"%s   %s",s.alarm<0?"LOW":s.alarm?"HIGH":"Peak",num); break;
        default: snprintf(line,sizeof line,"OK   %s",meter_hold_is_on()?"Resume":"Hold"); break;
        }
        static const uint8_t y[]={28,56,94,121,147,175};
        if (repaint || strcmp(last[i],line)) {
            font_update_string_box(0,y[i],320,repaint?NULL:last[i],line,
                i==0||i==2?t->highlight:t->text_primary,t->background,f,FONT_ALIGN_CENTER);
            strcpy(last[i],line);
        }
    }
}
