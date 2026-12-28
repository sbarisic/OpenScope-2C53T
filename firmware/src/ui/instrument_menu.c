#include "instrument_menu.h"
#include "mode_picker.h"
#include "battery.h"
#include "battery_profile.h"
#include "scope_state.h"
#include "scope_cal.h"
#include "scope_softkey.h"
#include "scope_mask.h"
#include "scope_strip.h"
#include "scope_timebase.h"
#include "softkey.h"
#include "acquire_rate.h"
#include "presenter.h"
#include "font.h"
#include "lcd.h"
#include "theme.h"
#include <stdio.h>
#include <string.h>

#ifdef CH1_STREAM
#include "battery_mark.h"
unsigned scope_trigger_value(char *out, unsigned n)
{
    const uint8_t src = fpga_acq_trig_source_get();
    const scope_state_t *ss = scope_state_get();
    const channel_state_t *channel = src ? &ss->ch2 : &ss->ch1;
    scope_cal_trigger_label(src + 1u, channel->vdiv_idx, fpga_acq_trig_q4_get(),
                            fpga_factory_zero_q8(src), out, n);
    return src + 1u;
}
#endif


/* Publish a coherent cursor and path to the display in one aligned store. */
typedef union { uint32_t word; menu_state_t path; } snapshot_t;
_Static_assert(sizeof(menu_state_t)==4,"menu snapshot must be one word");
static volatile uint32_t published;
menu_state_t menu_current(void) { return ((snapshot_t){.word=published}).path; }
static void publish(menu_state_t s)
{
#ifdef BATTERY_PROFILES
    if (!menu_is_battery(s.child)) bp_choice=BP_NORMAL;
#endif
    published=((snapshot_t){.path=s}).word;
}
void menu_cancel(void) { publish((menu_state_t){0}); }

#ifdef CH1_STREAM
void menu_reset_charged(void)
{
    ui_popup_overlay_cancel();
    publish((menu_state_t){IM_MODES,IM_BATTERY,DEST_SETTINGS,BM_CANCEL});
}
#endif

typedef struct {
    const char *title;
    uint8_t count;
    const char *labels[8];
    uint8_t children[8];
} panel_t;
/* The last minute is already buffered. Zoom changes only the plot. */
static const uint8_t history_seconds[]={15,30,60};
static volatile uint8_t history_span=2, battery_details;
static const panel_t panels[] = {
    [IM_BAT_SPAN] = {"Graph span",3,{"15 seconds","30 seconds","60 seconds"}},
    [IM_BAT_POWER] = {"Power mode",BP_COUNT,{"Normal","Eco (20%)","Off after 10 s"}},
    [IM_BAT_VIEW] = {"Battery view",2,{"Summary","Sensor data"}},
    [IM_MODES] = {"Select mode",MODE_TILE_COUNT,MODE_LABELS,{[DEST_TOOLSET]=IM_TOOLSET}},
    [IM_RETURN] = {"Select mode",MODE_TILE_COUNT,MODE_LABELS,{[DEST_TOOLSET]=IM_TOOLSET}},
    [IM_TOOLSET] = {"Toolset",3,TOOL_LABELS},
    [IM_ARROWS] = {"Arrows",4,{"V/div & time","Trigger level","Position","Mask tolerance"}},
    [IM_MEASURE] = {"Measure",3,{"Cursors","Mask","Readout"},{IM_CURSOR,IM_MASK,IM_READOUT}},
    [IM_TRIGGER] = {"Trigger",3,{"Mode","Source / edge","Level"},{IM_MODE,IM_EDGE,IM_LEVEL}},
    [IM_VIEW] = {"View",SCOPE_VIEW_COUNT,{"Time","FFT","Split","Waterfall","X-Y"}},
    [IM_CH1] = {"Channel 1",5,{"Enabled","Select channel","Coupling","Probe","Acquire"},{0,0,IM_COUPLING,IM_PROBE,IM_ACQUIRE}},
    [IM_CH2] = {"Channel 2",5,{"Enabled","Select channel","Coupling","Probe","Acquire"},{0,0,IM_COUPLING,IM_PROBE,IM_ACQUIRE}},
    [IM_WINDOW] = {"FFT window",5,{"Rectangular","Hann","Hamming","Blackman-Harris","Flat Top"}},
    [IM_SPAN] = {"Time span",4,{"1 s","2 s","5 s","10 s"}},
    [IM_CURSOR] = {"Cursors",4,{"Off","Time","Voltage","Both"}},
    [IM_MASK] = {"Mask",5,{"Teach","Cancel teaching","Stop on fail","Continue","Clear"}},
    [IM_READOUT] = {"Readout",SCOPE_STRIP_PRESET_COUNT,{"Basic","Levels","Timing","DC Levels","Counter"}},
    [IM_MODE] = {"Trigger mode",3,{"Auto","Normal","Single"}},
    [IM_EDGE] = {"Source / edge",4,{"CH1 rising","CH1 falling","CH2 rising","CH2 falling"}},
    [IM_LEVEL] = {"Trigger level",2,{"Adjust level","Set midpoint"}},
    [IM_COUPLING] = {"Coupling",2,{"DC","AC"}},
    [IM_PROBE] = {"Probe",2,{"1X","10X"}},
    [IM_ACQUIRE] = {"Both channels",3,{"Normal","Peak Detect","Averaging"}},
};
static bool modes(unsigned id) { return id==IM_MODES || id==IM_RETURN; }
static const channel_state_t *input_ch(unsigned ch)
{
    scope_state_t *ss=scope_state_get();
    return ch ? &ss->ch2 : &ss->ch1;
}
static bool enabled(unsigned id,unsigned i)
{
    if (i>=panels[id].count) return false;
    switch (id) {
    case IM_MODES: case IM_RETURN:
#ifndef CAN_LISTEN
        if (i==DEST_CAN) return false;
#endif
#ifndef CH1_STREAM
        if (i==DEST_STREAM) return false;
#endif
        break;
#ifdef BATTERY_PROFILES
    case IM_BAT_POWER: return !i || !bp_busy();
#endif
    case IM_ARROWS: return i!=3 || scope_mask_state()!=MASK_PF_EMPTY;
    case IM_CH1: case IM_CH2:
        if (i==1) return input_ch(id==IM_CH2)->enabled;
        if (i==4) return fpga_acq_peak_supported() && scope_view==SCOPE_VIEW_TIME;
        break;
    case IM_EDGE: return input_ch(i/2)->enabled;
    case IM_TRIGGER: return i!=1 || input_ch(0)->enabled || input_ch(1)->enabled;
    case IM_LEVEL: return i!=0 || scope_view==SCOPE_VIEW_TIME;
    case IM_MASK:
        if (scope_mask_state()==MASK_PF_EMPTY) return i==0;
        if (scope_mask_state()==MASK_PF_TEACHING) return i==1;
        return i>=2;
    }
    return true;
}

int menu_checked(menu_id_t id,unsigned ch)
{
    scope_state_t *ss=scope_state_get();
    switch (id) {
    case IM_BAT_SPAN: return history_span;
    case IM_BAT_VIEW: return battery_details;
#ifdef BATTERY_PROFILES
    case IM_BAT_POWER: return bp_active;
#endif
    case IM_MODES: return current_mode==MODE_SETTINGS ? DEST_SETTINGS : (int)current_mode;
    case IM_ARROWS:
        if (ss->cursor.mode!=CURSOR_OFF) return -1;
        return scope_mask_focus ? 3 : scope_trig_level_focus ? 1 : scope_hpos_focus ? 2 : 0;
    case IM_VIEW: return scope_view;
    case IM_CH1: case IM_CH2: return input_ch(id==IM_CH2)->enabled ? 0 : -1;
    case IM_WINDOW: return fft_get_config() ? (int)fft_get_config()->window : -1;
#ifdef DISPLAY_PIPELINE
    case IM_SPAN: return waterfall_seconds==1?0:waterfall_seconds==2?1:waterfall_seconds==5?2:3;
#endif
    case IM_CURSOR: return ss->cursor.mode;
    case IM_READOUT: return scope_strip_preset_get();
    case IM_MODE: return ss->trigger.mode;
    case IM_EDGE: return ss->trigger.source*2+ss->trigger.edge;
    case IM_LEVEL: return scope_trig_level_focus ? 0 : -1;
    case IM_COUPLING: return input_ch(ch)->coupling;
    case IM_PROBE: return input_ch(ch)->probe;
    case IM_ACQUIRE: return fpga_acq_mode_requested();
    case IM_MASK:
        if (enabled(id,2)) {
            scope_mask_summary_t m;
            scope_mask_summary(&m);
            return m.stop_on_fail ? 2 : 3;
        }
        break;
    default: break;
    }
    return -1;
}

static unsigned initial(unsigned id,unsigned ch)
{
    int checked=menu_checked(id,ch);
    if (checked>=0 && enabled(id,checked)) return checked;
    for (unsigned i=0;i<panels[id].count;i++) if (enabled(id,i)) return i;
    return 0;
}

/* Keep destination numbers stable for existing shortcuts and USB clients.
 * Toolset fills the free fourth tile on the left. */
void menu_tools(unsigned channel)
{
    publish((menu_state_t){IM_MODES,IM_TOOLSET,DEST_TOOLSET,channel!=0});
}
static unsigned tile(unsigned right,unsigned row)
{
    return right ? row+3 : row==3 ? DEST_TOOLSET : row;
}
void menu_modes(unsigned returning)
{
    meter_picker_cancel();
    ui_popup_overlay_cancel();
    publish((menu_state_t){.root=returning?IM_RETURN:IM_MODES,
        .row=returning?returning:initial(IM_MODES,0)});
}

void menu_open(menu_id_t root)
{
    ui_popup_overlay_cancel();
    if (root==menu_current().root) menu_cancel();
    else publish((menu_state_t){.root=root,.row=initial(root,root==IM_CH2)});
}

bool menu_key(button_id_t k)
{
    menu_state_t s=menu_current();
    if (current_mode==MODE_OSCILLOSCOPE && !modes(s.root)) {
        if (k==BTN_CH1 || k==BTN_CH2) {
            menu_open(k==BTN_CH1?IM_CH1:IM_CH2);
            return true;
        }
        int8_t slot=softkey_slot_for_button(k);
        if (slot>=0 && scope_softkey_press(slot)) return true;
    }
    if (!s.root) return false;
    if (menu_is_battery(s.child)) {
#ifdef BATTERY_PROFILES
        bp_touch();
        if (!bp_duty) return true; /* First tap wakes without changing anything. */
#endif
        if (s.child!=IM_BATTERY) {
            unsigned n=panels[s.child].count;
            if (k==BTN_UP || k==BTN_LEFT) s.sub=(s.sub+n-1)%n;
            if (k==BTN_DOWN || k==BTN_RIGHT) s.sub=(s.sub+1)%n;
            if (k==BTN_OK && !enabled(s.child,s.sub)) return true;
            if (k==BTN_OK) {
                if (s.child==IM_BAT_SPAN) history_span=s.sub;
                if (s.child==IM_BAT_VIEW) battery_details=s.sub;
#ifdef BATTERY_PROFILES
                if (s.child==IM_BAT_POWER) bp_choice=bp_target(s.sub,bp_busy());
#endif
            }
            if (k==BTN_MENU || k==BTN_OK) {
                s.child=IM_BATTERY;
                s.sub=2; /* Battery Diagnostics in Toolset */
            }
            publish(s);
            return true;
        }
#ifdef CH1_STREAM
        if (s.sub>BM_DIAG) {
            s.sub=battery_mark_key(s.sub,k);
            if (s.sub==BM_DIAG && s.row==DEST_SETTINGS) menu_cancel();
            else publish(s);
            return true;
        }
        if (k==BTN_TRIGGER || k==BTN_RIGHT) {
            s.sub=BM_CANCEL;
            publish(s);
            return true;
        }
#endif
        if (k==BTN_MOVE) s.child=IM_BAT_SPAN;
#ifdef BATTERY_PROFILES
        else if (k==BTN_SELECT) s.child=IM_BAT_POWER;
#endif
        else if (k==BTN_PRM) s.child=IM_BAT_VIEW;
        else if (k==BTN_MENU || k==BTN_LEFT || k==BTN_OK) s.child=IM_TOOLSET;
        else return true;
        if (s.child!=IM_TOOLSET) s.sub=initial(s.child,0);
        publish(s);
        return true;
    }
    if (s.child==IM_TOOLSET && s.sub==2 && (k==BTN_OK || k==BTN_RIGHT)) {
        s.child=IM_BATTERY;
        publish(s);
        return true;
    }
    unsigned id=s.child?s.child:s.root, ch=s.root==IM_CH2;
    uint8_t *row=s.child?&s.sub:&s.row;
    unsigned n=panels[id].count;
    if (k==BTN_MENU || (k==BTN_LEFT && !modes(id))) {
        if (s.child) s.child=s.sub=0;
        else if (s.root!=IM_RETURN) s=(menu_state_t){0};
    } else if (modes(id) && (k==BTN_LEFT || k==BTN_RIGHT || k==BTN_UP || k==BTN_DOWN)) {
        bool across=k==BTN_LEFT || k==BTN_RIGHT;
        bool right=mode_right_tile(*row)!=across;
        n=mode_column_height(right);
        unsigned i=mode_tile_row(*row)+(across?0:k==BTN_UP?n-1:1);
        for (unsigned j=0;j<n;j++,i+=k==BTN_UP?n-1:1) {
            unsigned dest=tile(right,i%n);
            if (enabled(id,dest)) { *row=dest; break; }
        }
    } else if (k==BTN_DOWN || k==BTN_UP) {
        unsigned i=*row;
        for (unsigned j=0;j<n;j++) {
            i=(i+(k==BTN_DOWN?1:n-1))%n;
            if (enabled(id,i)) { *row=i; break; }
        }
    } else if ((k==BTN_OK || k==BTN_RIGHT) && enabled(id,*row)) {
        unsigned next=panels[id].children[*row];
        if (next) {
            s.child=next;
            s.sub=initial(next,ch);
        } else if (k==BTN_OK) {
            menu_cancel();
            menu_apply(id,*row,ch);
            return true;
        }
    }
    publish(s);
    return true;
}

/* LCD RAM holds the panel. Keep its rectangle protected while the live
 * plot redraws underneath. Changing only focus costs two opaque rows. */
#define PW 152
#define RH 24
static menu_state_t drawn;
static unsigned theme_id, mask_state;
static const uint16_t *const view_icons[] = {
    [SCOPE_VIEW_TIME] = icon_scope,
    [SCOPE_VIEW_FFT] = icon_spectrum,
    [SCOPE_VIEW_SPLIT] = (const uint16_t[16]){
        0x0000, 0x0600, 0x0f00, 0x1986, 0x30cc, 0x0078, 0x0000, 0xffff,
        0xffff, 0x0000, 0x0300, 0x0330, 0x3330, 0x3333, 0x3333, 0x0000 },
    [SCOPE_VIEW_WATERFALL] = (const uint16_t[16]){
        0x0000, 0x7bde, 0x7bde, 0x0000, 0x19f8, 0x19f8, 0x0000, 0x73ce,
        0x73ce, 0x0000, 0x0fc6, 0x0fc6, 0x0000, 0x39fc, 0x39fc, 0x0000 },
    [SCOPE_VIEW_XY] = (const uint16_t[16]){
        0x0000, 0x0000, 0x0000, 0x381c, 0x6c36, 0xc663, 0xc3c3, 0xc183,
        0xc183, 0xc3c3, 0xc663, 0x6c36, 0x381c, 0x0000, 0x0000, 0x0000 },
};
_Static_assert(sizeof view_icons / sizeof *view_icons == SCOPE_VIEW_COUNT, "Missing scope view icon");

static void panel_row(unsigned id,unsigned i,unsigned x,unsigned y,bool focus,unsigned ch)
{
    const theme_t *t=theme_get();
    bool on=enabled(id,i);
    unsigned bg=focus?t->highlight:t->status_bar_bg;
    unsigned fg=focus?t->background:on?t->text_primary:t->text_secondary;
    bool checked=menu_checked(id,ch)==(int)i;
    const char *mark=panels[id].children[i]?">":"";
    const char *label=panels[id].labels[i];
#ifdef CH1_STREAM
    char level[24];
    if (id==IM_TRIGGER && panels[id].children[i]==IM_LEVEL) {
        char value[SOFTKEY_VALUE_MAX];
        scope_trigger_value(value,sizeof value);
        snprintf(level,sizeof level,"Level %s",value);
        label=level;
    }
#endif
    unsigned w=PW-4;
    lcd_fill_rect(x,y,w,4,bg);
    lcd_fill_rect(x,y+20,w,4,bg);
    lcd_fill_rect(x,y+4,16,16,bg);
    if (checked) {
        for (int j=0;j<4;j++) lcd_fill_rect(x+3+j,y+11+j,2,2,fg);
        for (int j=0;j<7;j++) lcd_fill_rect(x+6+j,y+14-j,2,2,fg);
    }
    unsigned left=16;
    if (id==IM_VIEW) {
        picker_icon(x+left,y+4,view_icons[i],focus || !on ? fg : t->highlight,bg);
        lcd_fill_rect(x+left+16,y+4,6,16,bg);
        left+=22;
    }
    unsigned width=w-left-14;
    const font_t *font=font_string_width(label,&font_medium)>width?&font_small:&font_medium;
    unsigned pad=(16-font->height)/2;
    if (pad) {
        lcd_fill_rect(x+left,y+4,width,pad,bg);
        lcd_fill_rect(x+left,y+20-pad,width,pad,bg);
    }
    font_draw_string_box(x+left,y+4+pad,width,label,fg,bg,font,FONT_ALIGN_LEFT);
    font_draw_string_box(x+w-14,y+4,14,mark,fg,bg,&font_medium,FONT_ALIGN_CENTER);
}

static void panel(unsigned id,unsigned row,unsigned old,unsigned x,unsigned y,
                  unsigned h,bool fresh,unsigned ch)
{
    const theme_t *t=theme_get();
    if (fresh) {
        lcd_fill_rect(x,y,PW,h,t->grid_center);
        lcd_fill_rect(x+1,y+1,PW-2,h-2,t->status_bar_bg);
        font_draw_string(x+9,y+5,id==IM_ARROWS && scope_state_get()->cursor.mode!=CURSOR_OFF ? "Cursors active" : panels[id].title,t->highlight,t->status_bar_bg,&font_medium);
    }
    for (unsigned i=0;i<panels[id].count;i++)
        if (fresh || (old!=row && (old==i || row==i)))
            panel_row(id,i,x+2,y+RH*(i+1),i==row,ch);
    if (id==IM_ACQUIRE && (fresh || old!=row)) {
        uint8_t rate=fpga_acq_rate_idx_get(), target=acquire_target(row,rate);
        char tb[14],msg[32];
        scope_timebase_label(target,tb,sizeof tb);
        snprintf(msg,sizeof msg,"%s %s/div",target==rate?"Keep":"Set",tb);
        font_draw_string_box(x+4,y+4*RH+3,PW-8,msg,t->ch1,t->status_bar_bg,&font_small,FONT_ALIGN_CENTER);
    }
}

/* Each column represents one ADC burst. Empty slots break the trace. */
static void battery_plot(const theme_t *t, battery_info_t b)
{
    const unsigned seconds=history_seconds[history_span];
    const unsigned dx=300/seconds;
    unsigned n=b.tick<seconds?b.tick:seconds;
    unsigned lo=65535, hi=0;
    for (unsigned i=0;i<n;++i) {
        unsigned v=battery_history(b.tick-i);
        if (v && v<lo) lo=v;
        if (v>hi) hi=v;
    }
    char label[32];
    if (hi) snprintf(label,sizeof label,"%u.%03u - %u.%03u V",lo/1000,lo%1000,hi/1000,hi%1000);
    else snprintf(label,sizeof label,"Waiting for data");
    font_draw_string_box(10,126,140,"Voltage history",t->text_secondary,t->background,
                         &font_small,FONT_ALIGN_LEFT);
    font_draw_string_box(150,126,160,label,t->text_primary,t->background,
                         &font_small,FONT_ALIGN_RIGHT);
    unsigned span=hi ? hi-lo+10 : 10;
    if (span<40) span=40;
    unsigned base=hi ? (hi+lo-span)/2 : 0;
    int last=-1;
    for (unsigned i=0;i<seconds;++i) {
        unsigned x=10+i*dx, age=seconds-1-i;
        unsigned v=age<n?battery_history(b.tick-age):0;
        uint16_t bg=i%(seconds/5)?t->status_bar_bg:t->background;
        if (!v || v<base || v>base+span) {
            lcd_fill_rect(x,145,dx,55,bg);
            last=-1;
            continue;
        }
        int y=53-(v-base)*52/span;
        int a=last>=0 && last<y?last:y;
        int z=last>y?last:y;
        /* Write the final column without clearing the whole chart. */
        lcd_fill_rect(x,145,dx,a,bg);
        lcd_fill_rect(x,145+a,dx,z-a+2,t->highlight);
        if (z<53) lcd_fill_rect(x,147+z,dx,53-z,bg);
        last=y;
    }
}

static void battery_bar(unsigned power)
{
    const char *labels[]={"Graph span",NULL,NULL,"View"};
    const char *values[]={history_span==0?"15 s":history_span==1?"30 s":"60 s",
                          NULL,NULL,battery_details?"Sensors":"Summary"};
#ifdef BATTERY_PROFILES
    static const char *const names[]={"Normal","Eco","Dim + off","Busy"};
    labels[1]="Power mode";
    values[1]=names[power];
#else
    (void)power;
#endif
#ifdef CH1_STREAM
    char full[14];
    if (battery_full_mv) snprintf(full,sizeof full,"%u.%03u V",battery_full_mv/1000,battery_full_mv%1000);
    else snprintf(full,sizeof full,"Default");
    labels[2]="Full charge";
    values[2]=full;
#endif
    softkey_draw_values(labels,values);
}

static void battery_draw(menu_state_t m,bool fresh)
{
    static uint32_t tick;
    static unsigned old;
    battery_info_t b=battery_info();
    unsigned power=BP_NORMAL;
#ifdef BATTERY_PROFILES
    power=bp_active ? bp_active : bp_busy() ? BP_COUNT : BP_NORMAL;
#endif
    bool popup=m.child!=IM_BATTERY;
    bool refresh=fresh || power!=old || tick!=b.tick;
    if (!refresh && (!popup || m.sub==drawn.sub)) return;
    const theme_t *t=theme_get();
    unsigned bg=t->background, strip=t->status_bar_bg;
    lcd_protect(0,0,0,0);
    if (fresh) {
        lcd_fill_rect(0,18,320,SOFTKEY_BAR_Y-18,bg);
        font_draw_string(10,23,"Battery Diagnostics",t->highlight,bg,&font_medium);
        lcd_fill_rect(10,47,83,34,t->text_secondary);
        lcd_fill_rect(93,56,4,16,t->text_secondary);
        lcd_fill_rect(12,49,79,30,bg);
    }
    if (fresh || power!=old) battery_bar(power);
    static const char *const states[]={"Pin error","Complete","Charging","Idle","Checking"};
    char str[48];
    unsigned color=b.mv && b.pct<=15?t->warning:t->success;
    if (b.mv) snprintf(str,sizeof(str),"%u%%",b.pct);
    else snprintf(str,sizeof(str),"--");
    font_draw_string_box(13,51,77,str,b.mv?color:t->text_secondary,bg,&font_medium,FONT_ALIGN_CENTER);
    unsigned w=battery_fill(b.pct)*75/100;
    if (w) lcd_fill_rect(14,72,w,5,color);
    if (w<75) lcd_fill_rect(14+w,72,75-w,5,strip);
    if (b.mv) snprintf(str,sizeof(str),"%u.%03u V",b.mv/1000,b.mv%1000);
    else snprintf(str,sizeof(str),"%s",b.valid<48?"ADC error":"-- V");
    font_draw_string_box(104,52,119,str,t->text_primary,bg,&font_large,FONT_ALIGN_CENTER);
    font_draw_string_box(223,56,93,states[b.state],b.state==BAT_CONFLICT?t->warning:t->highlight,
                         bg,&font_medium,FONT_ALIGN_CENTER);
    font_draw_string_box(202,25,108,b.usb?"USB connected":"No USB host",
                         b.usb?t->success:t->text_secondary,bg,&font_small,FONT_ALIGN_RIGHT);
    /* Freeze the plot under the choice panel. The live voltage stays visible. */
    if (!popup || fresh) {
        if (battery_details) {
            snprintf(str,sizeof str,"ADC %u   Ref %u   %u/64   Span %u mV",b.raw,b.ref,b.valid,b.spread);
            font_draw_string_box(10,88,300,str,t->text_primary,bg,&font_small,FONT_ALIGN_LEFT);
            if (b.valid>=48) snprintf(str,sizeof str,"ADC supply ~%u.%03u V",b.supply/1000,b.supply%1000);
            else snprintf(str,sizeof str,"ADC supply --");
            font_draw_string_box(10,105,165,str,t->highlight,bg,&font_small,FONT_ALIGN_LEFT);
            snprintf(str,sizeof str,"PC7 %s   PC14 %s",b.pins&1?"H":"L",b.pins&2?"H":"L");
            font_draw_string_box(175,105,135,str,t->text_secondary,bg,&font_small,FONT_ALIGN_RIGHT);
        } else {
#ifdef CH1_STREAM
            battery_runtime_t run=battery_runtime();
            if (run.state==RUN_ESTIMATE)
                snprintf(str,sizeof str,"~%u h %02u min",run.minutes/60,run.minutes%60);
            else if (run.state==RUN_LEARNING)
                snprintf(str,sizeof str,"Learning  %u/60 s",run.samples*30+run.window_seconds);
            else snprintf(str,sizeof str,"%s",run.state==RUN_UNSTEADY?"Unsteady":b.usb?"Paused on USB":"Unavailable");
            font_draw_string_box(10,94,105,"Time left",t->text_secondary,bg,&font_medium,FONT_ALIGN_LEFT);
            font_draw_string_box(115,94,195,str,run.minutes?t->highlight:t->text_primary,
                                 bg,&font_medium,FONT_ALIGN_RIGHT);
#else
            font_draw_string(10,94,"Battery voltage",t->text_secondary,bg,&font_medium);
#endif
        }
        battery_plot(t,b);
    }
    if (popup) {
        unsigned h=(panels[m.child].count+1)*RH+3;
        unsigned x=m.child==IM_BAT_SPAN?8:m.child==IM_BAT_POWER?80:160;
        panel(m.child,m.sub,drawn.sub,x,SOFTKEY_BAR_Y-h-3,h,fresh || old!=power,0);
    }
    tick=b.tick;
    old=power;
    lcd_protect(0,18,320,222);
}

void menu_uncover(void)
{
    lcd_protect(0,0,0,0);
    drawn=(menu_state_t){0};
}

bool menu_draw(void)
{
    menu_state_t m=menu_current();
    const theme_t *t=theme_get();
    unsigned ch=m.root==IM_CH2;
    bool restore=drawn.root && (m.root!=drawn.root || (drawn.child && !m.child));
    if (!m.root) {
        if (drawn.root) menu_uncover();
        return restore;
    }
#ifdef PAIRED_APPS
    if (m.root==IM_SWAP) {
        extern volatile unsigned swap_phase;
        m.row=swap_phase;
        if (drawn.root!=m.root || drawn.row!=m.row) {
            menu_uncover();
            lcd_fill_rect(0,18,320,222,t->background);
#ifdef RESIDENT
            const char *msg=m.row==2?"Starting SDR...":m.row==3?"SDR unavailable":"Switch to SDR?";
#else
            const char *msg=m.row==2?"Checking images...":m.row==3?"SDR switch refused":"Switch to SDR?";
#endif
            font_draw_string_center(160,44,msg,t->ch1,t->background,&font_large);
            font_draw_string_center(160,91,"Disconnect all leads and probes",t->text_primary,t->background,&font_medium);
#ifdef RESIDENT
            font_draw_string_center(160,116,"Screen goes dark during restart",t->text_primary,t->background,&font_medium);
            font_draw_string_center(160,195,m.row==1?"MENU  Cancel     OK  Start":m.row==3?"Verify SDR    MENU  Back":"Please wait",t->highlight,t->background,&font_medium);
#else
            font_draw_string_center(160,116,"Rewrites flash and restarts",t->text_primary,t->background,&font_medium);
            font_draw_string_center(160,143,"Keep power connected",t->text_primary,t->background,&font_medium);
            font_draw_string_center(160,195,m.row==1?"MENU  Cancel     OK  Install":m.row==3?"Check caches    MENU  Back":"Please wait",t->highlight,t->background,&font_medium);
#endif
            lcd_protect(0,18,320,222);
            drawn=m;
        }
        return restore;
    }
#endif
    unsigned mask=scope_mask_state();
    bool fresh=m.root!=drawn.root || m.child!=drawn.child ||
               theme_id!=theme_get_id() || mask!=mask_state;
    if (menu_is_battery(m.child)) {
#ifdef CH1_STREAM
        if (m.child==IM_BATTERY && m.sub>BM_DIAG) battery_mark_draw(m.sub,drawn.sub,fresh);
        else battery_draw(m,fresh || (m.child==IM_BATTERY && drawn.sub!=m.sub));
#else
        battery_draw(fresh);
#endif
        drawn=m;
        mask_state=mask;
        theme_id=theme_get_id();
        return restore;
    }
    if (!fresh && m.row==drawn.row && m.sub==drawn.sub) return false;
    lcd_protect(0,0,0,0);
    if (m.child==IM_TOOLSET) {
        tool_header(m.sub,fresh,t);
        for (unsigned i=0;i<3;i++) {
            if (!fresh && m.sub!=i && drawn.sub!=i) continue;
            tool_tile(i,panels[IM_TOOLSET].labels[i],m.sub==i,t);
        }
        lcd_protect(0,18,320,222);
    } else if (modes(m.root)) {
        if (fresh) mode_header(menu_checked(m.root,0),panels[m.root].labels,t);
        for (unsigned i=0;i<MODE_TILE_COUNT;i++) {
            if (!fresh && i!=m.row && i!=drawn.row) continue;
            mode_tile(i,panels[m.root].labels[i],m.row==i,!enabled(m.root,i),t);
        }
        lcd_protect(0,18,320,222);
    } else {
        bool right=m.root==IM_TRIGGER || m.root==IM_VIEW || m.root==IM_CH2;
        unsigned n=panels[m.root].count;
        if (m.child) {
            unsigned sub=panels[m.child].count+(m.child==IM_ACQUIRE);
            if (sub>n) n=sub;
        }
        unsigned h=(n+1)*RH+3,y=SOFTKEY_BAR_Y-h-3;
        unsigned x=right?160:8;
        panel(m.root,m.row,drawn.row,x,y,h,fresh,ch);
        if (m.child) panel(m.child,m.sub,drawn.sub,168-x,y,h,fresh,ch);
        lcd_protect(m.child?8:x,y,m.child?2*PW:PW,h);
    }
    mask_state=mask;
    theme_id=theme_get_id();
    drawn=m;
    return restore;
}
