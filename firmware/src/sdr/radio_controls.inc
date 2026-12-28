/* Four physical keys in panel order. Drawing and dispatch share this map.
 * An option picker edits a local index until OK, leaving the tuner running. */
#include "picker_tile.h"
#include "app_icons.h"

static const uint16_t *const app_icons[] = {
    [SPECTRUM]=icon_spectrum, [AM]=icon_am, [SCAN]=icon_scan, [CLOCK]=icon_clock,
    [FM]=icon_fm, [SETTINGS]=icon_settings, [RETURN]=icon_scope
};

enum radio_key {
    RK_NONE, RK_STEP, RK_SPAN, RK_VOLUME, RK_FILTER, RK_RANGE, RK_ZOOM, RK_SNAP,
    RK_LISTEN, RK_PLOT, RK_SEEK, RK_RESCAN, RK_PICK, RK_DETAIL, RK_BACK
};
static const uint8_t bindings[][SOFTKEY_N]={
    [SPECTRUM]={RK_STEP,RK_SPAN,RK_RANGE,RK_LISTEN},
    [AM]={RK_STEP,RK_VOLUME,RK_FILTER,RK_PLOT},
    [FM]={RK_STEP,RK_VOLUME,RK_RANGE,RK_SEEK},
    [SCAN]={RK_ZOOM,RK_RESCAN,RK_SNAP,RK_PICK},
    [CLOCK]={RK_DETAIL,RK_NONE,RK_NONE,RK_BACK},
    [REFUSED]={RK_NONE,RK_NONE,RK_NONE,RK_BACK}
};
static const char *const titles[]={
    NULL,"Tune step","Span","Volume","Filter","CH1 range","Zoom","Peak snap",
    "Listen","View","Station","Sweep","Tune","Display","Radio"
};
static unsigned choice;
static unsigned bar_state;
static uint8_t tiles_drawn;
static const char *const filters[]={"Narrow","Medium","Wide"};

static unsigned setting(unsigned id)
{
    switch(id) {
    case RK_STEP: return page==FM?fm_step:step;
    case RK_SPAN: return span;
    case RK_VOLUME: return volume;
    case RK_FILTER: return filter;
    case RK_RANGE: return range;
    case RK_ZOOM: return zoom;
    case RK_SNAP: return snap;
    case RK_SEEK: return !!seek_left;
    case RK_DETAIL: return details;
    default: return 0;
    }
}

static const char *value_text(unsigned id,unsigned n,char *buf)
{
    switch(id) {
    case RK_STEP: case RK_SPAN: {
        unsigned hz=id==RK_SPAN?spans[n]:page==FM?1000*fm_steps[n]:steps[n];
        if(hz<1000) snprintf(buf,16,"%u Hz",hz);
        else snprintf(buf,16,"%u kHz",hz/1000);
        break;
    }
    case RK_VOLUME:
        if(!n) return "Mute";
        snprintf(buf,16,"%u / 10",n);break;
    case RK_RANGE: snprintf(buf,16,"%u / 9",n);break;
    case RK_ZOOM: snprintf(buf,16,"%ux",1u<<n);break;
    case RK_FILTER: return filters[n];
    case RK_SNAP: return n?"On":"Off";
    case RK_LISTEN: return "AM";
    case RK_PLOT: case RK_PICK: return "Spectrum";
    case RK_SEEK: return n?"Cancel":"Seek";
    case RK_RESCAN: return "Repeat";
    case RK_DETAIL: return n?"Time":"Details";
    case RK_BACK: return "Menu";
    default: return "";
    }
    return buf;
}

static unsigned key_at(unsigned slot)
{
    return page==FM && !radio_wide() ? (slot==3?RK_BACK:RK_NONE) : bindings[page][slot];
}

static void radio_bar(void)
{
    const char *label[4],*value[4];
    char buf[4][16];
    unsigned state=page+1;
    for(unsigned i=0;i<4;i++) state=state*16u+setting(key_at(i));
    if(state==bar_state) return;
    for(unsigned i=0;i<4;i++) {
        unsigned id=key_at(i),n=setting(id);
        label[i]=titles[id];
        value[i]=value_text(id,n,buf[i]);
    }
    softkey_draw_values(label,value);
    bar_state=state;
}

/* Two columns, like the instrument picker. Paint only the two cells that
 * changed on navigation, with opaque text over the middle of each tile. */
static void tile(unsigned i,unsigned count,const char *s,bool active)
{
    unsigned h=count>8?24:count>6?37:43;
    unsigned w=(i+1==count && (count&1))?308:151;
    unsigned x=6+(i%2)*157,y=43+i/2*(h+4);
    if(count<=3) {x=6;w=308;y=43+i*(h+4);}
    const uint16_t *icon=picker?NULL:app_icons[menu[i]];
    draw_picker_tile(x,y,w,h,s,icon,active,false,radio_theme);
}

static unsigned options(void)
{
    static const uint8_t count[]={0,7,3,11,3,10,8,2};
    return picker==RK_STEP && page==FM?3:count[picker];
}

static void draw_tiles(void)
{
    unsigned count=picker?options():7,selected=picker?choice:selection;
    unsigned mask=radio_menu_tiles(tiles_drawn,selected,count);
    if(!mask) return;
    char buf[16];
    for(unsigned i=0;i<count;i++) {
        if(!(mask & (1u<<i))) continue;
        const char *s=picker?value_text(picker,i,buf):names[menu[i]];
        tile(i,count,s,i==selected);
    }
    tiles_drawn=selected;
}

static void apply_choice(void)
{
    if(choice==setting(picker)) return;
    switch(picker) {
    case RK_STEP:
        if(page==FM) fm_step=choice; else step=choice;
        break;
    case RK_SPAN: span=choice; view(page); break;
    case RK_FILTER: filter=choice; break;
    case RK_VOLUME: volume=choice; if(!volume) mute(); break;
    case RK_RANGE: range=choice; done=false; view(page); break;
    case RK_ZOOM: zoom=choice; done=false; view(SCAN); break;
    case RK_SNAP: snap=choice; break;
    }
}

static void picker_key(unsigned key,int dx,int dy)
{
    unsigned count=options();
    if(key==BTN_MENU || key==BTN_OK) {
        if(key==BTN_OK) apply_choice();
        picker=0;
        redraw=plot_dirty=true;
    } else if(count<=3) {
        choice=(choice+count+dx-dy)%count;
    } else if(dx) {
        if((choice^1u)<count) choice^=1u;
    } else if(dy) {
        unsigned rows=(count+1)/2;
        unsigned row=(choice/2+rows-dy)%rows;
        unsigned next=2*row+(choice&1u);
        choice=next<count?next:count-1;
    }
}

static void tune_cursor(void)
{
    frequency=snap?survey_snap(ram->survey,cursor,scan_right-scan_left):cursor;
    if(!frequency) frequency=1;
    from_scan=done=true;
    view(SPECTRUM);
}

static void panel_key(unsigned id)
{
    if(id && id<=RK_SNAP) {
        picker=id; choice=setting(id); redraw=true;
    } else switch(id) {
    case RK_LISTEN: view(AM);break;
    case RK_PLOT: view(SPECTRUM);break;
    case RK_SEEK: seek_toggle();break;
    case RK_RESCAN: done=false;view(SCAN);break;
    case RK_PICK: tune_cursor();break;
    case RK_DETAIL: details=!details;redraw=true;break;
    case RK_BACK: view(HOME);break;
    }
}
