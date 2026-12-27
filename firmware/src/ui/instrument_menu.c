#include "instrument_menu.h"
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
    if (s.child!=IM_BATTERY) bp_choice=BP_NORMAL;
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
#ifdef AWG
#define MODE_COUNT 8
#elif defined(PAIRED_APPS)
#define MODE_COUNT 7
#else
#define MODE_COUNT 6
#endif
static const panel_t panels[] = {
    [IM_MODES] = {"Select mode",MODE_COUNT,{"Oscilloscope","Multimeter","Signal Generator","CAN Monitor","USB Streaming","Settings","SDR","Toolset"},{[DEST_TOOLSET]=IM_TOOLSET}},
    [IM_RETURN] = {"Select mode",MODE_COUNT,{"Oscilloscope","Multimeter","Signal Generator","CAN Monitor","USB Streaming","Settings","SDR","Toolset"},{[DEST_TOOLSET]=IM_TOOLSET}},
    [IM_TOOLSET] = {"Toolset",3,{"CH1 Probe","CH2 Probe","Battery Diagnostics"}},
    [IM_ARROWS] = {"Arrows",4,{"V/div & time","Trigger level","Position","Mask tolerance"}},
    [IM_MEASURE] = {"Measure",3,{"Cursors","Mask","Readout"},{IM_CURSOR,IM_MASK,IM_READOUT}},
    [IM_TRIGGER] = {"Trigger",3,{"Mode","Source / edge","Level"},{IM_MODE,IM_EDGE,IM_LEVEL}},
    [IM_VIEW] = {"View",5,{"Time","FFT","Split","Waterfall","X-Y"}},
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
static bool right_tile(unsigned i) { return i>=3 && i<DEST_TOOLSET; }
static unsigned tile_row(unsigned i) { return right_tile(i)?i-3:i==DEST_TOOLSET?3:i; }
static unsigned height(unsigned right) { return right ? (MODE_COUNT==6?3:4) : (MODE_COUNT==8?4:3); }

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
    if (s.child==IM_BATTERY) {
#ifdef BATTERY_PROFILES
        bp_touch();
        if (!bp_duty) return true; /* First tap wakes without changing anything. */
#endif
#ifdef CH1_STREAM
        if (s.sub>BM_DIAG) {
            s.sub=battery_mark_key(s.sub,k);
            if (s.sub==BM_DIAG && s.row==DEST_SETTINGS) menu_cancel();
            else publish(s);
            return true;
        }
        if (k==BTN_RIGHT) {
            s.sub=BM_CANCEL;
            publish(s);
            return true;
        }
#endif
#ifdef BATTERY_PROFILES
        if (k==BTN_SELECT) {
            bp_choice=bp_target((bp_choice+1u)%BP_COUNT,bp_busy());
            return true;
        }
#endif
        if (k==BTN_MENU || k==BTN_LEFT || k==BTN_OK) {
            s.child=IM_TOOLSET;
            publish(s);
        }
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
        bool right=right_tile(*row)!=across;
        n=height(right);
        unsigned i=tile_row(*row)+(across?0:k==BTN_UP?n-1:1);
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
    const font_t *font=font_string_width(label,&font_medium)>w-30?&font_small:&font_medium;
    unsigned pad=(16-font->height)/2;
    if (pad) {
        lcd_fill_rect(x+16,y+4,w-30,pad,bg);
        lcd_fill_rect(x+16,y+20-pad,w-30,pad,bg);
    }
    font_draw_string_box(x+16,y+4+pad,w-30,label,fg,bg,font,FONT_ALIGN_LEFT);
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
    unsigned n=b.tick<BAT_HISTORY?b.tick:BAT_HISTORY;
    unsigned lo=65535, hi=0;
    for (unsigned i=0;i<n;++i) {
        unsigned v=battery_history(b.tick-i);
        if (v && v<lo) lo=v;
        if (v>hi) hi=v;
    }
    char label[32];
    if (hi) snprintf(label,sizeof(label),"60 s   %u - %u mV",lo,hi);
    else snprintf(label,sizeof(label),"No samples");
    font_draw_string_box(141,126,169,label,t->text_primary,t->background,
                         &font_small,FONT_ALIGN_RIGHT);
    unsigned span=hi ? hi-lo+10 : 10;
    if (span<40) span=40;
    unsigned base=hi ? (hi+lo-span)/2 : 0;
    int last=-1;
    for (unsigned i=0;i<BAT_HISTORY;++i) {
        unsigned x=10+i*5, age=BAT_HISTORY-1-i;
        unsigned v=age<n?battery_history(b.tick-age):0;
        uint16_t bg=i%10?t->status_bar_bg:t->background;
        if (!v || v<base || v>base+span) {
            lcd_fill_rect(x,145,5,55,bg);
            last=-1;
            continue;
        }
        int y=53-(v-base)*52/span;
        int a=last>=0 && last<y?last:y;
        int z=last>y?last:y;
        /* Write the final column without clearing the whole chart. */
        lcd_fill_rect(x,145,5,a,bg);
        lcd_fill_rect(x,145+a,5,z-a+2,t->highlight);
        if (z<53) lcd_fill_rect(x,147+z,5,53-z,bg);
        last=y;
    }
}

static void battery_draw(bool fresh)
{
    static uint32_t tick;
    battery_info_t b=battery_info();
#ifdef BATTERY_PROFILES
    static unsigned old;
    unsigned state=bp_active ? bp_active : bp_busy() ? BP_COUNT : BP_NORMAL;
    if (!fresh && tick==b.tick && old==state) return;
    old=state;
#else
    if (!fresh && tick==b.tick) return;
#endif
    tick=b.tick;
    const theme_t *t=theme_get();
    unsigned bg=t->background, panel=t->status_bar_bg;
    lcd_protect(0,0,0,0);
    if (fresh) {
        lcd_fill_rect(0,18,320,222,bg);
        font_draw_string(10,23,"Battery Diagnostics",t->highlight,bg,&font_medium);
        lcd_fill_rect(10,47,83,34,t->text_secondary);
        lcd_fill_rect(93,56,4,16,t->text_secondary);
        lcd_fill_rect(12,49,79,30,bg);
        lcd_fill_rect(0,209,320,31,panel);
#if defined(BATTERY_PROFILES) && defined(CH1_STREAM)
        font_draw_string(6,218,"MENU Back  SELECT Power  > Reset",t->text_primary,panel,&font_small);
#elif defined(BATTERY_PROFILES)
        font_draw_string(8,218,"MENU Back   SELECT Profile",t->text_primary,panel,&font_small);
#else
        font_draw_string(10,218,"MENU  Back",t->text_primary,panel,&font_small);
#endif
    }
    static const char *const states[]={"Check pins","Complete","Charging","Idle","Checking"};
    char str[48];
    unsigned color=b.mv && b.pct<=15?t->warning:t->success;
    if (b.mv) snprintf(str,sizeof(str),"%u%%",b.pct);
    else snprintf(str,sizeof(str),"--");
    font_draw_string_box(13,51,77,str,b.mv?color:t->text_secondary,bg,&font_medium,FONT_ALIGN_CENTER);
    unsigned w=battery_fill(b.pct)*75/100;
    if (w) lcd_fill_rect(14,72,w,5,color);
    if (w<75) lcd_fill_rect(14+w,72,75-w,5,panel);
    if (b.mv) snprintf(str,sizeof(str),"%u.%03u V",b.mv/1000,b.mv%1000);
    else snprintf(str,sizeof(str),"%s",b.valid<48?"ADC error":"-- V");
    font_draw_string_box(104,52,119,str,t->text_primary,bg,&font_large,FONT_ALIGN_CENTER);
    font_draw_string_box(223,56,93,states[b.state],b.state==BAT_CONFLICT?t->warning:t->highlight,
                         bg,&font_medium,FONT_ALIGN_CENTER);
    snprintf(str,sizeof(str),"ADC %u   Ref %u   %u/64   Span %u mV",b.raw,b.ref,b.valid,b.spread);
    font_draw_string_box(10,88,300,str,t->text_primary,bg,&font_small,FONT_ALIGN_LEFT);
    if (b.valid>=48) snprintf(str,sizeof(str),"ADC supply ~%u.%03u V",b.supply/1000,b.supply%1000);
    else snprintf(str,sizeof(str),"ADC supply --");
    font_draw_string_box(10,105,165,str,t->highlight,bg,&font_small,FONT_ALIGN_LEFT);
    snprintf(str,sizeof(str),"PC7 %s   PC14 %s",b.pins&1?"H":"L",b.pins&2?"H":"L");
    font_draw_string_box(175,105,135,str,t->text_secondary,bg,&font_small,FONT_ALIGN_RIGHT);
#ifdef BATTERY_PROFILES
    static const char *const profiles[]={"Normal","Eco 20%","Deep charge","Busy"};
    font_draw_string_box(202,25,110,profiles[state],state==BP_COUNT?t->warning:t->highlight,
                         bg,&font_small,FONT_ALIGN_RIGHT);
    font_draw_string_box(222,218,90,b.usb?"USB host":"No host",
                         b.usb?t->success:t->text_secondary,panel,&font_small,FONT_ALIGN_RIGHT);
#else
    font_draw_string_box(218,25,92,"Estimate",t->text_secondary,bg,&font_small,FONT_ALIGN_RIGHT);
    font_draw_string_box(130,218,180,b.usb?"USB host connected":"No USB host",
                         b.usb?t->success:t->text_secondary,panel,&font_small,FONT_ALIGN_RIGHT);
#endif
#ifdef CH1_STREAM
    battery_runtime_t run=battery_runtime();
    if (run.state==RUN_ESTIMATE)
        snprintf(str,sizeof str,"Run ~%uh %02um",run.minutes/60,run.minutes%60);
    else if (run.state==RUN_LEARNING)
        snprintf(str,sizeof str,"Run  %u/60 s",run.samples*30+run.window_seconds);
    else snprintf(str,sizeof str,"%s",run.state==RUN_UNSTEADY?"Run  Unsteady":"Run  --");
    font_draw_string_box(10,126,131,str,run.minutes?t->highlight:t->text_secondary,
                         bg,&font_small,FONT_ALIGN_LEFT);
#else
    font_draw_string(10,126,"History",t->text_secondary,bg,&font_small);
#endif
    battery_plot(t,b);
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
    if (m.child==IM_BATTERY) {
#ifdef CH1_STREAM
        if (m.sub>BM_DIAG) battery_mark_draw(m.sub,drawn.sub,fresh);
        else battery_draw(fresh || drawn.sub!=m.sub);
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
        if (fresh) {
            lcd_fill_rect(0,18,320,222,t->background);
            font_draw_string(8,25,"Toolset",t->highlight,t->background,&font_medium);
            lcd_fill_rect(0,210,320,30,t->status_bar_bg);
            font_draw_string_center(160,218,"MENU  Back     Up / Down     OK  Open",t->text_primary,t->status_bar_bg,&font_small);
        }
        font_draw_string_box(0,183,320,m.sub==2?"Voltage history and charger status":"10x probe compensation  /  Built-in GEN",
                             t->text_secondary,t->background,&font_small,FONT_ALIGN_CENTER);
        for (unsigned i=0;i<3;i++) {
            unsigned y=48+44*i;
            uint16_t bg=m.sub==i?t->highlight:t->status_bar_bg;
            lcd_fill_rect(8,y,304,11,bg);
            lcd_fill_rect(8,y+27,304,11,bg);
            font_draw_string_box(8,y+11,304,panels[IM_TOOLSET].labels[i],
                m.sub==i?t->background:t->text_primary,bg,&font_medium,FONT_ALIGN_CENTER);
        }
        lcd_protect(0,18,320,222);
    } else if (modes(m.root)) {
        if (fresh) {
            lcd_fill_rect(0,18,320,222,t->background);
            font_draw_string(7,21,"Select mode",t->text_primary,t->background,&font_medium);
            int i=menu_checked(m.root,0);
            font_draw_string_right(313,23,i<0?"Choose next":panels[IM_MODES].labels[i],
                                   t->highlight,t->background,&font_small);
            lcd_fill_rect(0,210,320,30,t->status_bar_bg);
            font_draw_string_center(160,218,i<0?"Arrows  Navigate      OK  Select":
                "MENU  Back     Arrows  Navigate     OK  Select",t->text_primary,t->status_bar_bg,&font_small);
        }
        for (unsigned i=0;i<MODE_COUNT;i++) {
            if (!fresh && i!=m.row && i!=drawn.row) continue;
            unsigned x=right_tile(i)?164:6, h=height(right_tile(i))==4?41:55;
            unsigned y=44+tile_row(i)*h;
            uint16_t bg=m.row==i?t->highlight:t->status_bar_bg;
            uint16_t fg=m.row==i?t->background:enabled(m.root,i)?t->text_primary:t->text_secondary;
            lcd_fill_rect(x,y,150,(h-19)/2,bg);
            lcd_fill_rect(x,y+(h-19)/2+16,150,(h-19)/2,bg);
            font_draw_string_box(x,y+(h-19)/2,150,panels[m.root].labels[i],fg,bg,&font_medium,FONT_ALIGN_CENTER);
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
