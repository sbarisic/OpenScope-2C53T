#ifdef CAN_LISTEN
#include "can_listen.h"
#include "ui.h"
#ifndef CAN_UI_TEST
#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "task.h"
#endif
#include "theme.h"
#include "softkey.h"
#include "can_font.h"
#include "font_blend.h"
#include "lcd.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

enum { LIST, DETAIL, SETUP, FILTERS, EDIT, STATS };
enum { INPUT_SOURCE, POLARITY, THRESHOLD, NOMINAL, FD_RATE, SAMPLE_POINT, INPUT_ROWS };
enum { ROWS=SOFTKEY_BAR_Y/16, COLS=40, PAGE=10 };
_Static_assert(ROWS==PAGE+3,"CAN body must fit above the softkeys");
static const char digits[]="0123456789ABCDEFX";
static const char *const source[]={"CH1 - CH2","CH1 only","CH2 only"
#ifdef CAN_IMAGE
    ,"SWCAN (CH1)"
#endif
};
static const char *const faults[]={"","FPGA version","Probe / range","SPI / DMA","No bank","Memory"};
static volatile uint8_t keys[16], put, take;
static struct {
    unsigned page, hist, index[2], offset, fmt, option, which, item, digit;
    bool ext, restart, exiting, perf;
    char pattern[9];
    cm_config draft;
    unsigned auto_counts;
    cr_frame chosen;
    bool selected, invalid, bar_valid;
    uint32_t bar_epoch;
    uint16_t choices[CM_HISTORY];
    unsigned count;
    uint32_t anchor;
    bool latch;
    uint8_t prior[64];
    uint8_t valid[ROWS];
    char cache[ROWS][COLS];
    uint64_t marks[ROWS];
    uint16_t colors[ROWS];
} u;

static bool reset_pending;
void cl_ui_reset(void)
{
    reset_pending=false;
    memset(&u,0,sizeof u);
    take=put=0;
}

void cl_ui_invalidate(void)
{
    memset(u.valid,0,sizeof u.valid);
    u.bar_valid=false;
}

volatile bool cl_display_hold, cl_display_busy;

/* Both the input task and the CDC console can enqueue keys. Publish one
 * key at a time and never retain a key for another instrument. */
bool cl_queue_key(unsigned k)
{
    taskENTER_CRITICAL();
    if (cl_state==CL_OFF || cl_state==CL_ENTER || cl_state==CL_LEAVE || cl_state==CL_CLEAR || reset_pending || u.exiting) {
        taskEXIT_CRITICAL();
        return false;
    }
    unsigned next=(put+1)&15;
    if (next!=take) {
        keys[put]=k;
        __DMB();
        put=next;
        taskEXIT_CRITICAL();
        return true;
    }
    taskEXIT_CRITICAL();
    return false;
}

void cl_key(unsigned k) { (void)cl_queue_key(k); }

/* Fixed cells let a payload keep its columns when digits change. Rasterize
 * only the rows whose characters or highlights changed. Use the leased
 * pool for the strip, never the display task's stack. */
static void line(unsigned y, unsigned style, uint64_t accent, const char *fmt,...)
{
    char text[64];
    va_list ap;
    va_start(ap,fmt);
    vsnprintf(text,sizeof text,fmt,ap);
    va_end(ap);
    size_t n=strlen(text);
    if (n<COLS) memset(text+n,' ',COLS-n);
    if (u.valid[y] && u.colors[y]==style && u.marks[y]==accent &&
        !memcmp(u.cache[y],text,COLS)) return;
    u.valid[y]=1;
    u.colors[y]=style;
    u.marks[y]=accent;
    memcpy(u.cache[y],text,COLS);
    const theme_t *t=theme_get();
    uint16_t bg=style==1 ? t->menu_selected_bg : style==2 ? t->status_bar_bg : t->background;
    uint16_t fg=style==2 ? t->highlight : style==3 ? t->warning : t->text_primary;
    uint16_t normal[16], highlight[16];
    coverage_palette(normal,bg,fg);
    if (accent) coverage_palette(highlight,bg,t->highlight);
    uint16_t *pix=cl_session->strip;
    for (unsigned i=0;i<COLS;i++) {
        unsigned c=(uint8_t)text[i];
        uint16_t *cell=pix+i*8;
        if (c<33 || c>126) {
            for (unsigned j=0;j<16;j++)
                for (unsigned x=0;x<8;x++) cell[j*320+x]=bg;
            continue;
        }
        const uint8_t *glyph=can_font[c-33];
        const uint16_t *ink=(accent>>i)&1 ? highlight : normal;
        for (unsigned j=0;j<16;j++) {
            for (unsigned x=0;x<8;x+=2) {
                unsigned pair=*glyph++;
                cell[j*320+x]=ink[pair>>4];
                cell[j*320+x+1]=ink[pair&15];
            }
        }
    }
    lcd_blit_rect(0,y*16,320,16,pix);
}
static void blank(unsigned lo,unsigned hi)
{
    for (unsigned j=lo;j<=hi;j++) line(j,0,0," ");
}

static unsigned wrap(unsigned v,int d,unsigned n) { return (v+n+d)%n; }
static unsigned clip(int x,int max) { return x<0 ? 0 : x>max ? (unsigned)max : (unsigned)x; }

/* Copy one record under a short critical section. An age is relative to
 * the head observed at the start of this redraw. Never follow a slot that
 * has already been recycled into a different record while we were drawing. */
static bool read_row(cm_session *s,unsigned index,cm_row *out,bool consume)
{
    bool ok=true;
    taskENTER_CRITICAL();
    if (u.hist) {
        const cr_frame *m=cm_back(s,index+(uint32_t)(s->written-u.anchor));
        if (m) out->frame=*m;
        else ok=false;
        out->changed=out->interval=0;
    } else {
        *out=s->live[index];
        if (consume && cl_state==CL_RUN) s->live[index].changed=0;
    }
    taskEXIT_CRITICAL();
    return ok;
}

static void choices(cm_session *s)
{
    u.count=0;
    u.anchor=s->written;
    unsigned n=u.hist ? s->retained:s->rows;
    for (unsigned i=0;i<n;i++) {
        cm_row r;
        if (s->filter[CM_DISPLAY].n && (!read_row(s,i,&r,false) ||
            !cm_match(&s->filter[CM_DISPLAY],&r.frame))) continue;
        u.choices[u.count++]=i;
    }
    unsigned *sel=u.index+u.hist;
    if (*sel>=u.count) *sel=u.count ? u.count-1 : 0;
    u.selected=false;
    if (u.count) {
        cm_row row;
        if (read_row(s,u.choices[*sel],&row,false)) {
            u.chosen=row.frame;
            u.selected=true;
        }
    }
}

static void filter_type_press(void) { u.which^=1; u.item=0; }

static void edit_key(cm_session *s,unsigned k,int d)
{
    cm_filter *f=&s->filter[u.which];
    if (u.page==EDIT) {
        unsigned n=u.ext ? 8:3;
        char *c=u.pattern+u.digit;
        if (k==BTN_MENU) u.page=FILTERS;
        if (k==BTN_LEFT || k==BTN_RIGHT) u.digit=wrap(u.digit,d,n);
        if (k==BTN_UP || k==BTN_DOWN)
            *c=digits[wrap((unsigned)(strchr(digits,*c)-digits),-d,17)];
        if (k==BTN_OK && f->n<CM_RULES) {
            cm_rule rule;
            u.invalid=!cm_parse(&rule,u.pattern);
            if (!u.invalid) {
                f->rule[f->n]=rule;
                __DMB();
                f->n++;
                u.page=FILTERS;
                u.item=0;
                u.index[0]=u.index[1]=0;
            }
        }
        return;
    }
    if (k==BTN_MENU) { u.page=LIST; return; }
    if (k==BTN_LEFT || k==BTN_RIGHT) filter_type_press();
    if (k==BTN_UP || k==BTN_DOWN) u.item=wrap(u.item,d,f->n+2);
    if (k!=BTN_OK) return;
    if (!u.item) {
        if (f->n>=CM_RULES) return;
        u.page=EDIT;
        u.invalid=false;
        u.digit=0;
        u.ext=u.selected && (u.chosen.flags&CR_EXT);
        snprintf(u.pattern,sizeof u.pattern,u.ext ? "%08lX":"%03lX",
            (unsigned long)(u.selected ? u.chosen.id : 0));
    } else {
        taskENTER_CRITICAL();
        if (u.item==1) f->n=0;
        else {
            unsigned i=u.item-2;
            f->n--;
            f->rule[i]=f->rule[f->n];
        }
        taskEXIT_CRITICAL();
        u.index[0]=u.index[1]=u.item=0;
    }
}

/* The display task consumes queued USB and handheld presses alike. Build
 * the same four slots for dispatch and drawing, including editor pages. */
static void view_press(void) { u.hist^=1; u.page=LIST; }
static void frame_press(void)
{
    u.page=u.page==DETAIL ? LIST:DETAIL;
    u.latch=true;
    u.offset=0;
}
static void filters_press(void) { u.page=FILTERS; u.item=0; }
static void preview_threshold(void)
{
    /* The running band can be manual or belong to a different source. */
    int count=cl_auto_threshold(u.draft);
    u.auto_counts=count<3 ? 3 : clip(count,252);
}

static void input_press(void)
{
    u.draft=cl_session->config;
    u.page=SETUP;
    u.option=INPUT_SOURCE;
    preview_threshold();
}

static void apply_input(void)
{
    u.restart=true;
    cl_request(false,false);
    u.page=LIST;
}

static void all_auto(void)
{
    u.draft.threshold=u.draft.rate=u.draft.data_rate=u.draft.point=0;
}

static void field_auto(void)
{
    switch (u.option) {
    case THRESHOLD: u.draft.threshold=0; break;
    case NOMINAL: u.draft.rate=0; break;
    case FD_RATE: u.draft.data_rate=0; break;
    case SAMPLE_POINT: u.draft.point=0; break;
    }
}

static void select_field(void)
{
    if (u.option==THRESHOLD && !u.draft.threshold) u.draft.threshold=u.auto_counts;
    else field_auto();
}
static void format_press(void) { u.fmt=(u.fmt+1)%3; }
static void back_press(void) { u.page=u.page==EDIT ? FILTERS:LIST; }
static void width_press(void)
{
    u.ext=!u.ext;
    u.invalid=false;
    u.digit=0;
    strcpy(u.pattern,u.ext ? "00000000":"000");
}

static void view_value(char *b,uint8_t n) { snprintf(b,n,"%s",u.hist ? "History":"Live IDs"); }
static void frame_value(char *b,uint8_t n) { snprintf(b,n,"%s",u.page==DETAIL ? "< Back":"Details"); }
static void filters_value(char *b,uint8_t n)
{
    const cm_filter *f=cl_session->filter;
    const char *v=f[CM_DISPLAY].n ? (f[CM_CAPTURE].n ? "Both":"Display") :
                  f[CM_CAPTURE].n ? "Capture":"Off";
    snprintf(b,n,"%s",v);
}
static void input_value(char *b,uint8_t n)
{
    unsigned src=cl_session->config.source;
    snprintf(b,n,"%s",src==CM_SWCAN ? "SWCAN":src==CM_DIFF ? "Diff":src==CM_CH1 ? "CH1":"CH2");
}
static void format_value(char *b,uint8_t n) { snprintf(b,n,"%s",u.fmt==2 ? "Binary":u.fmt ? "Decimal":"Hex"); }
static void back_value(char *b,uint8_t n) { snprintf(b,n,"< Back"); }
static void width_value(char *b,uint8_t n) { snprintf(b,n,"%s",u.ext ? "29-bit":"11-bit"); }
static void type_value(char *b,uint8_t n) { snprintf(b,n,"%s",u.which ? "Capture":"Display"); }

static const char *const input_labels[INPUT_ROWS]={"Source","Dominant","Threshold","Nominal","FD data","Sample point"};
static void all_value(char *b,uint8_t n) { snprintf(b,n,"All auto"); }
static void field_value(char *b,uint8_t n)
{
    snprintf(b,n,"%s",u.option==THRESHOLD && !u.draft.threshold ? "Manual":"Auto");
}
static void apply_value(char *b,uint8_t n) { snprintf(b,n,"Apply"); }
static void cancel_value(char *b,uint8_t n) { snprintf(b,n,"Cancel"); }

static softkey_bar_t can_bar(void)
{
    softkey_bar_t bar={0};
    if (u.page==SETUP) {
        bar.key[0]=(softkey_t){"Reset",all_value,all_auto,NULL};
        if (u.option==THRESHOLD || (u.option==NOMINAL && u.draft.rate) ||
            (u.option==FD_RATE && u.draft.data_rate) || (u.option==SAMPLE_POINT && u.draft.point))
            bar.key[1]=(softkey_t){"Set to",field_value,select_field,NULL};
        bar.key[2]=(softkey_t){"Setup",apply_value,apply_input,NULL};
        bar.key[3]=(softkey_t){"Menu",cancel_value,back_press,NULL};
    } else if (u.page==FILTERS || u.page==EDIT) {
        if (u.page==EDIT) bar.key[0]=(softkey_t){"ID width",width_value,width_press,NULL};
        if (u.page==FILTERS) bar.key[0]=(softkey_t){"Filter",type_value,filter_type_press,NULL};
        bar.key[3]=(softkey_t){"Menu",back_value,back_press,NULL};
    } else {
        bar.key[0]=(softkey_t){"View",view_value,view_press,NULL};
        if (u.selected) bar.key[1]=(softkey_t){"Frame",frame_value,frame_press,NULL};
        bar.key[2]=(softkey_t){"Filters",filters_value,filters_press,NULL};
        bar.key[3]=u.page==DETAIL ? (softkey_t){"Format",format_value,format_press,NULL} :
                                   (softkey_t){"Input",input_value,input_press,NULL};
    }
    return bar;
}

static void draw_bar(void)
{
    softkey_bar_t bar=can_bar();
    uint32_t epoch=softkey_bar_epoch(&bar);
    if (u.bar_valid && u.bar_epoch==epoch) return;
    if (!u.bar_valid)
        lcd_fill_rect(0,ROWS*16,LCD_WIDTH,SOFTKEY_BAR_Y-ROWS*16,theme_get()->background);
    softkey_bar_draw(&bar);
    u.bar_epoch=epoch;
    u.bar_valid=true;
}

#ifdef RS3_CAN
#include "rs3_system.h"
#endif
static void control(cm_session *s,unsigned k)
{
    int8_t slot=softkey_slot_for_button(k);
    if (slot>=0) {
        softkey_bar_t bar=can_bar();
        softkey_bar_press(&bar,slot);
        return;
    }
    int d=k==BTN_LEFT || k==BTN_UP ? -1 : 1;
    if (u.page==FILTERS || u.page==EDIT) { edit_key(s,k,d); return; }
    if (u.page==SETUP) {
        cm_config *c=&u.draft;
        if (k==BTN_MENU) u.page=LIST;
        bool sw=c->source==CM_SWCAN;
        if (k==BTN_UP || k==BTN_DOWN) {
            do u.option=wrap(u.option,d,INPUT_ROWS);
            while (sw && u.option!=INPUT_SOURCE && u.option!=NOMINAL && u.option!=SAMPLE_POINT);
        }
        if (k==BTN_LEFT || k==BTN_RIGHT) {
            switch(u.option) {
            case INPUT_SOURCE: {
                unsigned next=wrap(c->source,d,sizeof source/sizeof source[0]);
                if (sw || next==CM_SWCAN) *c=(cm_config){0};
                c->source=next;
                c->threshold=0;
                preview_threshold();
                break;
            }
            case POLARITY:
                c->invert^=1;
                c->threshold=0;
                preview_threshold();
                break;
            case THRESHOLD: {
                int next=(int)(c->threshold ? c->threshold:u.auto_counts)+d;
                c->threshold=next<3 || next>252 ? 0:next;
                break;
            }
            case NOMINAL:
                do c->rate=wrap(c->rate,d,CR_RATES+1);
                while (sw && c->rate && c->rate!=CR_SW_NORMAL && c->rate!=CR_SW_FAST);
                break;
            case FD_RATE: c->data_rate=wrap(c->data_rate,d,3); break;
            case SAMPLE_POINT: {
                unsigned i=wrap(c->point ? c->point-59 : 0,d,32);
                c->point=i ? i+59 : 0;
                break;
            }
            }
        }
        if (k==BTN_AUTO) field_auto();
        if (k==BTN_OK) apply_input();
        return;
    }
    if (k==BTN_MENU) {
        if (u.page==LIST) { u.exiting=true; cl_request(false,true); }
        else u.page=LIST;
    } else if (k==BTN_OK) {
        cl_request(cl_state!=CL_RUN,false);
    } else if (k==BTN_AUTO) u.page=u.page==STATS ? LIST:STATS;
    else if (u.page==STATS && (k==BTN_LEFT || k==BTN_RIGHT)) u.perf=!u.perf;
    else if (k==BTN_UP || k==BTN_DOWN || k==BTN_LEFT || k==BTN_RIGHT) {
        bool vert=k==BTN_UP || k==BTN_DOWN;
        if (u.page==DETAIL) u.offset=clip((int)u.offset+d*(vert ? (u.fmt==2 ? 4:8):1),63);
        else if (u.page==LIST && u.count)
            u.index[u.hist]=clip((int)u.index[u.hist]+d*(vert ? 1:PAGE),u.count-1);
    }
}

/* Seven cells between the identifier and the FD flag. Round directly
 * from the sample ticks, retaining microseconds for sub-second traffic. */
static void interval_ms(char value[16],uint32_t ticks)
{
    const uint32_t per_ms=CR_HZ/1000;
    if (!ticks) { strcpy(value,"-"); return; }
    unsigned scale=1000, decimals=3;
    uint32_t ms=ticks/per_ms, remainder=ticks%per_ms;
    while (decimals && ms>=1000000u/scale) {
        scale/=10;
        decimals--;
    }
    unsigned fraction=(remainder*scale+per_ms/2)/per_ms;
    if (fraction==scale) {
        ms++;
        fraction=0;
        if (decimals && ms==1000000u/scale) decimals--;
    }
    if (decimals) snprintf(value,16,"%lu.%0*u",(unsigned long)ms,(int)decimals,fraction);
    else snprintf(value,16,"%lu",(unsigned long)ms);
}

static void nominal_kbps(char text[20],unsigned rate)
{
    unsigned bps=cr_baud[rate];
    if (bps%1000) snprintf(text,20,"%u.%03u kbps",bps/1000,bps%1000);
    else snprintf(text,20,"%u kbps",bps/1000);
}

static void list_view(cm_session *s)
{
    unsigned sel=u.index[u.hist], start=sel/PAGE*PAGE;
    line(1,2,0,"%-8s %3u/%-3u   OK %-4s   AUTO stats",u.hist ? "HISTORY":"LIVE IDs",
         u.count ? sel+1:0,u.count,cl_state==CL_RUN ? "stop":"run");
    line(2,0,0,"ID       %7s   DATA 0..7",u.hist ? "Time ms":"dt (ms)");
    for (unsigned j=0;j<PAGE;j++) {
        unsigned i=start+j;
        cm_row r;
        if (i>=u.count || !read_row(s,u.choices[i],&r,true)) {
            line(j+3,0,0,"%s",!i ? (s->total ? "No matching frames":"Waiting for valid frames"):"");
            continue;
        }
        cr_frame *m=&r.frame;
        char id[10],payload[18]={0},value[16];
        snprintf(id,sizeof id,m->flags&CR_EXT ? "%08lX":"%03lX",(unsigned long)m->id);
        uint64_t changed=0;
        for (unsigned k=0;k<m->len && k<8;k++) {
            payload[2*k]=digits[m->data[k]>>4];
            payload[2*k+1]=digits[m->data[k]&15];
            if (r.changed & (UINT64_C(1)<<k)) changed |= UINT64_C(3)<<(19+k*2);
        }
        if (m->flags&CR_RTR) strcpy(payload,"REMOTE");
        if (u.hist) snprintf(value,sizeof value,"%lu",(unsigned long)(m->ticks/12500%10000000));
        else interval_ms(value,r.interval);
        line(j+3,i==sel,changed,"%-8s %7s %c %-16s%c%2u",id,value,
             m->flags&CR_FD ? 'F':' ',payload,(r.changed>>8) ? '*' : m->len>8 ? '+':' ',m->len);
    }
}

static void detail(cm_session *s)
{
    if (!u.selected) { u.page=LIST; list_view(s); return; }
    unsigned sel=u.choices[u.index[u.hist]];
    uint8_t change[64]={0};
    cr_frame m=u.chosen;
    if (!u.hist) {
        taskENTER_CRITICAL();
        cm_watch(s,sel);
        m=s->live[sel].frame;
        memcpy(change,s->selected_change,64);
        if (cl_state==CL_RUN) memset(s->selected_change,0,64);
        taskEXIT_CRITICAL();
    } else {
        if (u.latch) {
            memset(u.prior,0,sizeof u.prior);
            u.latch=false;
            for (unsigned j=sel+1;j<s->retained;j++) {
                cm_row prev;
                if (!read_row(s,j,&prev,false)) break;
                cr_frame *p=&prev.frame;
                if (m.id!=p->id || ((m.flags^p->flags)&CR_EXT)) continue;
                if (m.epoch==p->epoch)
                    for (unsigned i=0;i<m.len && i<p->len;i++) u.prior[i]=p->data[i]^m.data[i];
                break;
            }
        }
        memcpy(change,u.prior,64);
    }
    line(1,2,0,"ID %08lX  %s  DLC %u  %u bytes",(unsigned long)m.id,
         m.flags&CR_FD ? "FD":"CAN",m.dlc,m.len);
    line(2,0,0,"%lu us  %s %s %s %s",(unsigned long)(m.ticks*2/25),
         m.flags&CR_EXT ? "EXT":"STD",m.flags&CR_BRS ? "BRS":"",
         m.flags&CR_ESI ? "ESI":"",m.flags&CR_ACK ? "ACK":"NO ACK");
    if (u.offset>=m.len) u.offset=m.len ? m.len-1:0;
    unsigned cols=u.fmt==2 ? 4:8, width=u.fmt==2 ? 8:u.fmt==1 ? 3:2;
    unsigned start=u.offset/(cols*8)*cols*8;
    /* Classical payloads occupy at most two rows, even in binary. */
    cm_gm gm;
    bool gmlan=cm_gm_id(&m,&gm);
    for (unsigned row=0; row<8; row++) {
        if (row==2 && gmlan) {
            line(3+row,2,0,"GM Pri %u  PID %04X  Rsv %02X  Src %02X",
                 gm.priority,gm.pid,gm.reserved,gm.source);
            continue;
        }
        unsigned j=start+row*cols;
        if (j>=m.len) {
            line(3+row,0,0,"%s",!j && (m.flags&CR_RTR) ? "Remote request":"");
            continue;
        }
        char buf[44];
        unsigned pos=snprintf(buf,sizeof buf,"%02X ",j);
        uint64_t marked=0;
        for (unsigned i=j;i<j+cols && i<m.len;i++) {
            buf[pos++]=i==u.offset ? '>':' ';
            if (u.fmt==2) {
                for (int b=7;b>=0;b--) {
                    if ((change[i]>>b)&1) marked|=UINT64_C(1)<<pos;
                    buf[pos++]=digits[(m.data[i]>>b)&1];
                }
            } else {
                if (change[i]) marked|=((UINT64_C(1)<<width)-1)<<pos;
                pos+=snprintf(buf+pos,sizeof buf-pos,u.fmt ? "%3u":"%02X",m.data[i]);
            }
        }
        buf[pos]=0;
        line(3+row,u.offset>=j && u.offset<j+cols,marked,"%s",buf);
    }
    line(11,2,0,"%s    Byte %u    %s",u.fmt==2 ? "BIN":u.fmt ? "DEC":"HEX",
         u.offset,u.hist ? "History":"Live");
    line(12,0,0,"Arrows pick byte   OK %-4s   AUTO stats",cl_state==CL_RUN ? "stop":"run");
}

static void options(cm_session *s)
{
    cm_config c=u.draft;
    line(1,2,0,"CAN INPUT    Up/Down pick   L/R change");
    bool sw=c.source==CM_SWCAN;
    for (unsigned i=0;i<INPUT_ROWS;i++) {
        char value[32]="Auto";
        const char *label=input_labels[i];
        switch (i) {
        case INPUT_SOURCE: strcpy(value,source[c.source]); break;
        case POLARITY: strcpy(value,sw ? "Above ~2 V":c.invert ? "Below threshold":"Above threshold"); break;
        case THRESHOLD:
            if (sw) { label="Wake burst"; strcpy(value,"~8 V for 10.24 us"); }
            else if (c.threshold) snprintf(value,sizeof value,"Manual  %u counts",c.threshold);
            else snprintf(value,sizeof value,"Auto  ~%u counts",u.auto_counts);
            break;
        case NOMINAL: if (c.rate) nominal_kbps(value,c.rate); break;
        case FD_RATE:
            if (sw) { label="SWCAN rates"; strcpy(value,"33.333 / 83.333 kbps"); }
            else if (c.data_rate) snprintf(value,sizeof value,"%u kbps",1000u*c.data_rate);
            else strcpy(value,"Auto (1000/2000 kbps)");
            break;
        case SAMPLE_POINT: if (c.point) snprintf(value,sizeof value,"%u%%",c.point); break;
        }
        bool chosen=u.option==i;
        line(2+i,chosen,0,"%c %-13s %s",chosen ? '>':' ',label,value);
    }
    line(8,0,0," ");
    line(9,2,0,"%s",u.option>=THRESHOLD ? "AUTO resets only the selected field":
         sw ? "MOVE resets SWCAN timing":"MOVE resets threshold and timing");
    if (s->high && cl_state!=CL_FAULT)
        line(10,s->raw ? 3:0,0,"Active %s  %u..%u counts%s",source[s->config.source],
             s->low,s->high,s->raw ? " (raw)":"");
    else line(10,0,0,"Active band unavailable");
    line(11,0,0,"%s",u.option==THRESHOLD ? "SELECT toggles Auto / Manual":
         sw ? "Match CH1 probe factor before use":c.source ? "Match probe factor before use":"Match both probe factors");
    line(12,2,0,"OK apply and run    MENU cancel");
}

static void filter_view(cm_session *s)
{
    cm_filter *f=s->filter+u.which;
    line(1,2,0,"%s FILTER    %u/%u",u.which ? "CAPTURE":"DISPLAY",f->n,CM_RULES);
    if (u.page==EDIT) {
        line(2,0,0,"%s identifier",u.ext ? "Extended":"Standard");
        line(3,1,UINT64_C(1)<<u.digit,"%s",u.pattern);
        line(4,0,0,"%*s^",u.digit,"");
        line(5,u.invalid ? 3:0,0,"%s",u.invalid ? "ID exceeds format width":"X matches one hex digit");
        blank(6,10);
        line(11,0,0,"Left/Right digit    Up/Down value");
        line(12,2,0,"OK add     MENU cancel");
        return;
    }
    unsigned start=u.item/PAGE*PAGE;
    for (unsigned j=0;j<PAGE;j++) {
        unsigned i=start+j;
        char text[38]="";
        if (!i) strcpy(text,f->n==CM_RULES ? "List full":"+ Add / edit selected ID");
        else if (i==1) strcpy(text,"Clear list (allow all)");
        else if (i-2<f->n) {
            cm_rule r=f->rule[i-2];
            unsigned n=r.extended ? 8:3;
            for (unsigned k=0;k<n;k++) {
                unsigned shift=(n-1-k)*4;
                text[k]=((r.mask>>shift)&15) ? digits[(r.value>>shift)&15]:'X';
            }
        }
        line(2+j,i==u.item,0,"%s",text);
    }
    line(12,2,0,"OK %-6s   %s",!u.item ? (f->n==CM_RULES ? "full":"add") :
         u.item==1 ? "clear":"remove",u.which ? "Only matches enter history":"Stored frames stay in history");
}

static void stats(cm_session *s)
{
    if (u.perf) {
        uint64_t missed;
        taskENTER_CRITICAL();
        missed=s->rx.missed;
        taskEXIT_CRITICAL();
        line(1,2,0,"PERFORMANCE   L/R counts   AUTO back");
        line(2,0,0,"Peak queue           %lu / %u",(unsigned long)s->high_water,CM_PACKETS-1);
        line(3,0,0,"Peak SPI cycles      %lu",(unsigned long)s->spi_cycles);
        line(4,0,0,"Peak decode cycles   %lu",(unsigned long)s->worst_cycles);
        line(5,0,0,"Bank time            327.68 us");
        line(6,s->discarded ? 3:0,0,"Discard reads        %lu",(unsigned long)s->discarded);
        line(7,missed ? 3:0,0,"Missing banks        %lu",(unsigned long)(missed/4096));
        line(8,0,0,"Input                %s",source[s->config.source]);
        line(9,0,0,"Threshold band       %u .. %u",s->low,s->high);
        line(10,2,0,"Minimum free bytes at last stop");
        if (s->heap_free || s->stack_free) {
            line(11,0,0,"Reader stack         %lu",(unsigned long)s->stack_free);
            line(12,0,0,"RTOS heap            %lu",(unsigned long)s->heap_free);
        } else {
            line(11,0,0,"Stop to measure stack and heap");
            blank(12,12);
        }
        return;
    }
    if (s->config.source==CM_SWCAN || s->rx.wakes)
        line(1,2,0,"Wake %lu   L/R timing   AUTO back",(unsigned long)s->rx.wakes);
    else line(1,2,0,"STATISTICS    L/R timing   AUTO back");
    const char *names[]={"Valid frames","Classical","FD","Live IDs","Untracked frames","CRC errors",
        "Stuff errors","Format errors","Capture gaps","Filtered"};
    uint32_t values[]={s->total,s->total-s->fd,s->fd,s->rows,s->untracked,
        s->rx.errors[0],s->rx.errors[1],s->rx.errors[2],s->rx.errors[3],s->filtered};
    for (unsigned j=0;j<sizeof values/sizeof values[0];j++)
        line(j+2,j>=4 && j<=8 && values[j] ? 3:0,0,"%-21s %10lu",names[j],(unsigned long)values[j]);
    line(12,0,0,"Max queue %lu  Decode %lu cyc",(unsigned long)s->high_water,
         (unsigned long)s->worst_cycles);
}

static void draw_frame(void)
{
    if (u.exiting) {
#ifndef CAN_UI_TEST
        static TickType_t deadline;
        if (u.exiting && !u.valid[0]) {
            deadline=xTaskGetTickCount()+pdMS_TO_TICKS(1500);
            line(0,2,0,"Stopping CAN...");
        }
        if ((int32_t)(xTaskGetTickCount()-deadline)>=0)
            line(0,3,0,"Still stopping CAN - waiting for FPGA");
#endif
        return;
    }
    cm_session *s=cl_session;
    if (cl_state==CL_ENTER || !s) {
        if (cl_state==CL_FAULT) cl_request(false,true);
        return;
    }
    if (reset_pending) {
        if (cl_state!=CL_STOPPED && cl_state!=CL_FAULT) return;
        /* DMA is stopped. Keep the session invisible to the higher
         * priority shell and input tasks until the clear is complete. */
        cl_state=CL_CLEAR;
        cl_ui_reset();
        cm_start(s);
        cl_state=CL_STOPPED;
        cl_request(true,false);
        return;
    }
    if (u.restart && (cl_state==CL_STOPPED || cl_state==CL_FAULT)) {
        s->config=u.draft;
        u.restart=false;
        cl_request(true,false);
    }
    while (take!=put) {
        unsigned key=keys[take];
        take=(take+1)&15;
#ifdef RS3_CAN
        if(key<=BTN_POWER) rs_key_sound(key);
        if(key==BTN_SAVE && !sys_panel.open) {system_open(); continue;}
        if(sys_panel.open && key!=CL_KEY_EXIT && key!=CL_KEY_RESET) {
            system_key(key);
            if(!sys_panel.open) cl_ui_invalidate();
            continue;
        }
#endif
        if (key==CL_KEY_RESET) {
            reset_pending=true;
            cl_request(false,false);
            return;
        }
        if (key==CL_KEY_EXIT) {
            u.exiting=true;
            cl_request(false,true);
        } else if (!u.restart) control(s,key);
        if (u.exiting) { u.valid[0]=0; return; }
    }
#ifdef RS3_CAN
    if(sys_panel.open) {system_draw();return;}
#endif
    if (cl_state==CL_FAULT)
        line(0,3,0,"CAN fault: %s    PRM setup",faults[cl_error]);
    else {
        char rate[20]="Waiting";
        unsigned nominal=s->rx.rate;
        if (nominal) nominal_kbps(rate,nominal);
        else if (s->rx.candidate) strcpy(rate,"Checking");
        if (s->config.source==CM_SWCAN) {
            char count[12];
            uint32_t wakes=s->rx.wakes;
            if (wakes>99999) strcpy(count,"99999+");
            else snprintf(count,sizeof count,"%lu",(unsigned long)wakes);
            line(0,2,0,"SW %s %s Wake %s%s%s",cl_state==CL_RUN ? "RUN":"STOP",rate,count,
                 s->rx.clipped ? " CLIP":"",s->untracked ? " FULL":"");
        } else line(0,2,0,"CAN %s %s FD %s%s%s",cl_state==CL_RUN ? "RUN":"STOP",rate,
            s->rx.confirmed_fd==2 ? "2 Mbps":s->rx.confirmed_fd==1 ? "1 Mbps":"--",
            s->rx.clipped ? " CLIP":"",s->untracked ? " FULL":"");
    }
    if (u.page==LIST) choices(s);
    switch (u.page) {
    case LIST: list_view(s); break;
    case DETAIL: detail(s); break;
    case SETUP: options(s); break;
    case STATS: stats(s); break;
    default: filter_view(s); break;
    }
    draw_bar();
}

void cl_draw(void)
{
    taskENTER_CRITICAL();
    if (cl_display_hold) { taskEXIT_CRITICAL(); return; }
    cl_display_busy=true;
    taskEXIT_CRITICAL();
    draw_frame();
    __DMB();
    cl_display_busy=false;
}
#endif
