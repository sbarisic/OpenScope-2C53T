/* Handheld program editor. Input owns the model. Display copies a compact
 * snapshot under a short critical section so DMA can keep using its bank. */
#include "awg_ui.h"
#include "awg_store.h"
#include "signal_gen.h"
#include "lcd.h"
#include "font.h"
#include "theme.h"
#include "softkey.h"
#include "scope_state.h"
#include "scope_cal.h"
#ifndef AW_UI_TEST
#include "fpga.h"
#include "FreeRTOS.h"
#include "task.h"
#endif
#include <stdio.h>
#include <string.h>

enum { CLOSED, HOME, EDIT, POINT, SETUP, LIB, NAME, CONFIRM, BASIC };
enum { MODE, WAVE, FREQ, VPP, MID, DUTY, PHASE, UNIT, LENGTH, DELAY, REPEAT, SPEED, EDIT_N };
enum { SOURCE, INTERVAL, CHANNEL, SLOPE, LEVEL, OVERLAP, IDLE, IDLE_MV, SETUP_N };
enum { SLOT, LOAD, SAVE, RENAME, DELETE, LIB_N };
static const char *const waves[]={"Sine","Square","Triangle","Saw","Full rect","Half rect","Pulse","Noise","Custom A","Custom B","Custom C"};
static const char *const modes[]={"Continuous","One shot","Burst","Sequence"};
static const char *const sources[]={"Manual","Delay","Edge","Periodic"};
static const char *const policy[]={"Ignore","Restart","Queue one"};
static const char *const idle[]={"Zero","Voltage","First","Last"};
static const char *const state[]={"Stopped","Armed","Running","Idle","FAULT"};
static const char *const kind[]={"Ramp","Hold","Step","Curve"};
static const char *const edit_label[]={"Playback","Shape","Frequency","Amplitude","Midpoint","Duty","Phase","Length in","Length","Pre-delay","Repeat list","DAC rate"};
static const char *const setup_label[]={"Start","Time","Channel","Slope","Level","If busy","Idle","Idle voltage"};
static const char *const lib_label[]={"Slot","Load","Save copy","Rename","Delete"};
static const char *const home_label[]={"Output","Program","Waveform","Trigger / Idle","Library"};
static const char alphabet[]=" ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";
static unsigned page,row,step,point,digit,slot,used,operation,letter;
static char name[AW_NAME];
static const char *notice,*invalid;
static unsigned bad;
static volatile uint32_t epoch;
static bool initialized;
static unsigned last_state;
typedef struct {
    char title[20], detail[32], value[5][24], hint[46], increment[12];
    const char *label[5];
    uint8_t page, running, first, total, level, terminal, manual, valid, noise;
    uint8_t plot[148],real[148],sel,marker,warning;
} view;
static view screen;
static uint32_t scale(void)
{
    uint32_t n=1;
    for (unsigned i=0;i<digit;i++) n*=10;
    return n;
}
static int adjust(int value,int lo,int hi,int delta)
{
    value+=delta;
    return value<lo?lo:value>hi?hi:value;
}
static unsigned cycle(unsigned v,int n,int d) { return ((int)v+n+d)%n; }
static aw_program *model(void)
{
    return page==EDIT || page==POINT || page==SETUP?aw_draft:aw_active;
}
bool aw_visible(void) {return page!=CLOSED;}
uint32_t aw_epoch(void) {return epoch;}
static void refresh(void);
static void open_draft(unsigned target)
{
    if (aw_live.pending) {notice="Change pending";return;}
    *aw_draft=*aw_active;
    row=digit=0;
    page=target;
}
static void points(void)
{
    if (aw_custom(aw_draft,step)<0) {notice="3 custom shapes already used";return;}
    point=0; digit=2; page=POINT;
}

static void change_step(button_id_t b)
{
    aw_program *p=aw_draft;
    aw_step *s=&p->step[step];
    if (b==BTN_MOVE) step=(step+1)%p->count;
    if (b==BTN_CH1) {
        if (p->count==AW_STEPS) { notice="Eight steps maximum"; return; }
        memmove(s+1,s,sizeof *s*(p->count-step));
        p->count++; step++; p->mode=AW_SEQUENCE;
    }
    if (b==BTN_CH2) {
        aw_remove(p,step);
        if (step>=p->count) step=p->count-1;
    }
    if (b==BTN_AUTO && p->count>1) {
        unsigned to=(step+1)%p->count;
        aw_step temp=*s; *s=p->step[to]; p->step[to]=temp; step=to;
    }
}
static void adjust_program(int d)
{
    aw_program *p=aw_draft;
    aw_step *s=&p->step[step];
    int amount=d*(int)scale();
    if (page==SETUP) {
        switch(row) {
        case SOURCE:p->source=cycle(p->source,4,d); break;
        case INTERVAL:p->interval_ms=adjust(p->interval_ms,1,3600000,amount); break;
        case CHANNEL:p->channel^=1; break;
        case SLOPE:p->falling^=1; break;
        case LEVEL:p->level=adjust(p->level,3,252,amount); break;
        case OVERLAP:p->policy=cycle(p->policy,3,d); break;
        case IDLE:p->idle=cycle(p->idle,4,d); break;
        case IDLE_MV:p->idle_mv=adjust(p->idle_mv,0,3300,amount); break;
        }
        return;
    }
    switch(row) {
    case MODE:p->mode=cycle(p->mode,4,d); break;
    case WAVE:
        do s->wave=cycle(s->wave,AW_CUSTOM+AW_SHAPES,d);
        while (s->wave>=AW_CUSTOM && !p->shape[s->wave-AW_CUSTOM].n);
        break;
    case FREQ:s->mhz=adjust(s->mhz,1,1000000000,amount); break;
    case VPP:s->vpp=adjust(s->vpp,0,3300,amount); break;
    case MID:s->mid=adjust(s->mid,0,3300,amount); break;
    case DUTY:s->duty=adjust(s->duty,1,99,amount); break;
    case PHASE:s->phase=adjust(s->phase,0,359,amount); break;
    case UNIT:s->timed^=1; break;
    case LENGTH:s->length=adjust(s->length,1,3600000,amount); break;
    case DELAY:s->delay_ms=adjust(s->delay_ms,0,3600000,amount); break;
    case REPEAT:p->repeat^=1; break;
    case SPEED:
#ifdef AWG_LAB
        p->rate=cycle(p->rate,4,d);
#else
        p->rate=cycle(p->rate,3,d);
#endif
        break;
    }
}
static void adjust_point(button_id_t b)
{
    aw_shape *a=&aw_draft->shape[aw_draft->step[step].wave-AW_CUSTOM];
    aw_point *q=a->p+point;
    int amount=(int)scale();
    bool interior=point && point+1<a->n;
    if (b==BTN_MOVE) point=(point+1)%a->n;
    if (b==BTN_SELECT && point+1<a->n) q->kind=(q->kind+1)%4;
    if (b==BTN_PRM) digit=(digit+1)%5;
    if (b==BTN_UP || b==BTN_DOWN) q->y=adjust(q->y,0,4095,b==BTN_UP?amount:-amount);
    if (interior && (b==BTN_LEFT || b==BTN_RIGHT))
        q->x=adjust(q->x,q[-1].x+1,q[1].x-1,b==BTN_RIGHT?amount:-amount);
    if (b==BTN_CH1) {
        if (a->n==AW_POINTS || point+1>=a->n || q[1].x-q->x<=1) {notice="No room after point";return;}
        memmove(q+2,q+1,(a->n-point-1)*sizeof *q);
        q[1].x=(q->x+q[2].x)/2; q[1].y=(q->y+q[2].y)/2;
        point++; a->n++;
    }
    if (b==BTN_CH2 && interior) {
        memmove(q,q+1,(a->n-point-1)*sizeof *q); a->n--;
    }
    if (b==BTN_AUTO) {q->kind=AW_CURVE; q->bend=q->bend>=100?-100:q->bend+10;}
}
static void info(void)
{
    name[0]=0;
    notice=aw_store(AW_INFO,slot,aw_draft,name,&used);
}
static void library(button_id_t b)
{
    int d=b==BTN_LEFT || b==BTN_DOWN?-1:1;
    if (b==BTN_MENU) {
        if (page!=LIB) { page=LIB; info(); }
        else {page=HOME;row=4;}
    } else if (page==CONFIRM && b==BTN_OK) {
        notice=aw_store(operation,slot,aw_active,name,&used);
        page=LIB;
        if (!notice) {info(); notice="Library updated";}
    } else if (page==NAME) {
        if (b==BTN_LEFT || b==BTN_RIGHT) letter=cycle(letter,AW_NAME-1,d);
        if (b==BTN_UP || b==BTN_DOWN) {
            const char *c=strchr(alphabet,name[letter]);
            name[letter]=alphabet[cycle(c?c-alphabet:0,sizeof alphabet-1,d)];
        }
        if (b==BTN_OK) {
            int k=AW_NAME-2;
            while (k>=0 && name[k]==' ') name[k--]=0;
            if (k<0) {memset(name,' ',AW_NAME-1);notice="Name required";return;}
            page=CONFIRM;
        }
    } else if (page==LIB) {
        if (b==BTN_UP || b==BTN_DOWN) row=cycle(row,LIB_N,-d);
        if (b==BTN_LEFT || b==BTN_RIGHT) { slot=cycle(slot,AW_SLOTS,d); info(); }
        if (b!=BTN_OK || !row) return;
        if (row==LOAD) {
            notice=aw_store(AW_LOAD,slot,aw_draft,name,&used);
            if (!notice) notice=aw_apply();
            if (!notice) { page=HOME; step=row=0; notice="Loaded, output stopped"; }
        } else {
            if (!name[0] && row!=SAVE) {notice="Empty slot";return;}
            operation=row==DELETE?AW_DELETE:row==SAVE?AW_SAVE:AW_RENAME;
            if (row==DELETE) page=CONFIRM;
            else {
                if (!name[0]) snprintf(name,sizeof name,"WAVE%02u",slot+1);
                size_t len=strlen(name);
                memset(name+len,' ',AW_NAME-1-len);
                page=NAME; letter=0;
            }
        }
    }
}

bool aw_key(button_id_t b)
{
    if (!page && b!=BTN_MOVE) return false;
    notice=NULL;
    if (!page) {
        if (gen_fsk_active()) return false;
        if (siggen_get_config()->output_enabled) siggen_enable(false);
        if (!initialized) { aw_default(aw_active); initialized=true; }
        page=HOME; step=row=0;
    } else if (b==BTN_TRIGGER) {
        aw_stop();
        notice=aw_busy()?"Stop failed":"Stopped, DAC zero";
    }
    else if (page>=LIB) library(b);
    else if (page==HOME) {
        if (b==BTN_MENU) {
            if (aw_busy()) return false; /* MENU can open Scope with GEN running */
            page=CLOSED;
        }
        if (aw_live.state==AW_ARMED && b==BTN_OK) row=0;
        if (b==BTN_UP || b==BTN_DOWN) row=cycle(row,5,b==BTN_UP?-1:1);
        if (b==BTN_SELECT) {
            if (aw_live.state==AW_PLAYING && aw_active->source==AW_MANUAL) aw_fire();
            else { open_draft(EDIT); if (page==EDIT) points(); }
        }
        if (b==BTN_MOVE || b==BTN_PRM || b==BTN_SAVE || b==BTN_OK) {
            if (b==BTN_MOVE) row=1;
            if (b==BTN_PRM) row=3;
            if (b==BTN_SAVE) row=4;
            if (!row) {
                if (aw_busy() && aw_live.state!=AW_IDLE) aw_stop();
                else notice=aw_play();
            } else if (row==4) {
                if (aw_busy() || aw_live.pending) notice="Stop before library";
                else { page=LIB; row=0; info(); }
            } else if (row==3) open_draft(SETUP);
            else {
                bool edit_points=row==2;
                open_draft(EDIT);
                if (edit_points && page==EDIT) points();
            }
        }
    } else if (b==BTN_MENU || b==BTN_OK) {
        if (b==BTN_OK) {
            notice=aw_apply();
            if (notice) {refresh();return true;}
        }
        page=HOME; step=row=0;
    } else if (page==POINT) adjust_point(b);
    else {
        if (b==BTN_UP || b==BTN_DOWN) {
            row=cycle(row,page==EDIT?EDIT_N:SETUP_N,b==BTN_UP?-1:1);
            digit=page==EDIT && row==FREQ?3:0;
        }
        if (b==BTN_LEFT || b==BTN_RIGHT) adjust_program(b==BTN_LEFT?-1:1);
        if (b==BTN_SELECT) {
            unsigned last=page==SETUP?(row==INTERVAL?6:row==LEVEL?2:3):
                row==FREQ?8:row==DUTY?1:row==PHASE?2:row==LENGTH || row==DELAY?6:3;
            digit=digit>=last?0:digit+1;
        }
        if (page==EDIT) {
            if (b==BTN_PRM) points();
            else change_step(b);
        }
    }
    refresh();
    return true;
}
void aw_leave(bool scope)
{
    if (aw_busy() && (!scope || aw_live.edge)) aw_stop();
    page=scope && aw_busy()?HOME:CLOSED;
    step=row=0;
    refresh();
}
void aw_ui_tick(void)
{
    aw_service();
    unsigned s=aw_live.state+8*aw_live.step+64*aw_live.pending+128*aw_live.ignored+aw_live.missed;
    if (page && last_state!=s) {last_state=s;refresh();}
}
static void field(char *v,unsigned size,unsigned i,const aw_program *p,const aw_step *s)
{
#define VALUE(...) snprintf(v,size,__VA_ARGS__)
    if (page==SETUP) {
        const scope_state_t *ss=scope_state_get();
        const channel_state_t *ch=p->channel?&ss->ch2:&ss->ch1;
        switch(i) {
        case SOURCE: VALUE("%s",sources[p->source]);break;
        case INTERVAL: VALUE("%lu ms",(unsigned long)p->interval_ms);break;
        case CHANNEL: VALUE("CH%u",p->channel+1);break;
        case SLOPE: VALUE("%s",p->falling?"Falling":"Rising");break;
        case LEVEL:
            scope_cal_trigger_label(p->channel+1,ch->vdiv_idx,p->level*16,
                                    fpga_factory_zero_q8(p->channel),v,size);
            if (!strcmp(v,"No ref")) VALUE("ADC %u",p->level);
            break;
        case OVERLAP: VALUE("%s",policy[p->policy]);break;
        case IDLE: VALUE("%s",idle[p->idle]);break;
        case IDLE_MV: VALUE("%u mV",p->idle_mv);break;
        }
    } else if (page==EDIT) {
        switch(i) {
        case MODE: VALUE("%s",modes[p->mode]);break;
        case WAVE: VALUE("%s",waves[s->wave]);break;
        case FREQ: VALUE("%lu.%03lu Hz",(unsigned long)s->mhz/1000,(unsigned long)s->mhz%1000);break;
        case VPP: VALUE("%u mVpp",s->vpp);break;
        case MID: VALUE("%u mV",s->mid);break;
        case DUTY: VALUE("%u%%",s->duty); break;
        case PHASE: VALUE("%u deg",s->phase);break;
        case UNIT: VALUE("%s",p->mode==AW_SEQUENCE && s->timed?"ms":"cycles");break;
        case LENGTH: VALUE("%lu",(unsigned long)s->length);break;
        case DELAY: VALUE("%lu ms",(unsigned long)s->delay_ms);break;
        case REPEAT: VALUE("%s",p->repeat?"Yes":"No"); break;
        case SPEED: VALUE("%lu kS/s",(unsigned long)aw_rate(p)/1000);break;
        }
    } else if (page==LIB && !i) VALUE("%02u %s",slot+1,name[0]?name:"Empty");
    else if (page==HOME) {
        switch(i) {
        case 0:
            if (aw_live.state==AW_IDLE || aw_live.state==AW_ARMED)
                VALUE("%s %u mV",state[aw_live.state],aw_live.idle*3300u/4095);
            else VALUE("%s",state[aw_live.state]);
            break;
        case 1: VALUE("%s",modes[p->mode]);break;
        case 2: VALUE("%s",waves[s->wave]);break;
        case 3: VALUE("%s",sources[p->source]);break;
        case 4: VALUE("16 slots");break;
        }
    }
#undef VALUE
}

static void refresh(void)
{
    if (!page) { epoch++;return; }
    view *v=&screen;
    memset(v,0,sizeof *v);
    aw_program *p=model();
    if (step>=p->count) step=0;
    unsigned i=page==HOME && aw_live.state==AW_PLAYING?aw_live.step:step;
    if (i>=p->count) i=0;
    const aw_step *s=p->step+i;
    invalid=(p==aw_draft || !aw_busy())?aw_validate(p,&bad):NULL;
    v->marker=255;
    unsigned n=s->mhz?aw_rate(p)*1000u/s->mhz:0;
    v->valid=!invalid;
    v->noise=s->wave==SIGGEN_NOISE;
    if (!invalid && (page==HOME || page==POINT)) {
        uint32_t offset=((uint64_t)s->phase<<32)/360;
        uint32_t seed=0x456789ab;
        for (unsigned x=0;x<148;x++) {
            uint32_t phase=page==POINT ? (uint64_t)x*UINT32_MAX/147 : ((uint64_t)x<<32)/148;
            seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
            v->plot[x]=255-aw_code(p,i,phase+(page==POINT?0:offset),seed)*255/4095;
            uint64_t k=(uint64_t)x*aw_rate(p)*1000/(148ull*s->mhz);
            uint32_t tick=k*s->inc+k*s->rem/(aw_rate(p)*1000);
            v->real[x]=255-aw_code(p,i,tick+offset,seed)*255/4095;
        }
    }
#define HINT(...) snprintf(v->hint,sizeof v->hint,__VA_ARGS__)
#define TITLE(...) snprintf(v->title,sizeof v->title,__VA_ARGS__)
#define DETAIL(...) snprintf(v->detail,sizeof v->detail,__VA_ARGS__)
    v->page=page;
    v->running=aw_live.state;
    v->manual=aw_active->source==AW_MANUAL;
    snprintf(v->increment,sizeof v->increment,"x%lu",(unsigned long)scale());
    if (page==EDIT && row==FREQ) {
        unsigned unit=digit/3;
        snprintf(v->increment,sizeof v->increment,"%u %s",
                 digit%3==0?1:digit%3==1?10:100,unit==0?"mHz":unit==1?"Hz":"kHz");
    }
    if (page==POINT) {
        const aw_shape *a=&p->shape[s->wave-AW_CUSTOM];
        const aw_point *q=a->p+point;
        v->marker=q->x*147u/65535;
        v->terminal=point+1==a->n;
        unsigned mv=(s->low+s->span*q->y/4095u)*3300u/4095u;
        v->level=255-(s->low+s->span*q->y/4095u)*255/4095;
        TITLE("Point %u / %u",point+1,a->n);
        if (v->terminal) DETAIL("End");
        else if (q->kind==AW_CURVE) DETAIL("Curve %+d",q->bend);
        else DETAIL("%s",kind[q->kind]);
        snprintf(v->value[0],24,"Time %u.%02u%%",q->x*100u/65535,q->x*10000u/65535%100);
        if (invalid) snprintf(v->value[1],24,"Level %u",q->y);
        else snprintf(v->value[1],24,"%u mV",mv);
        HINT("OK Apply     MENU Cancel");
    } else if (page==NAME || page==CONFIRM) {
        TITLE("%s slot %02u",operation==AW_DELETE?"Delete":operation==AW_SAVE?"Save":"Rename",slot+1);
        DETAIL("%s",page==NAME?"Edit name":"Confirm");
        snprintf(v->value[0],24,"%s",name);
        v->marker=letter;
        HINT("OK %s     MENU Cancel",page==NAME?"Next":"Confirm");
    } else {
        unsigned first=row>4?row-4:0;
        v->first=first;
        v->total=page==EDIT?EDIT_N:page==SETUP?SETUP_N:5;
        v->sel=row-first;
        for (unsigned k=0;k<5;k++) {
            unsigned j=k+first;
            v->label[k]=page==EDIT?edit_label[j]:page==SETUP?setup_label[j]:
                        page==LIB?lib_label[j]:home_label[j];
            field(v->value[k],sizeof v->value[k],j,p,s);
        }
        if (page==LIB) {
            TITLE("Wave library");
            DETAIL("%u / 16 used",used);
            HINT("L/R Slot    OK Select    MENU Back");
        } else if (page==HOME) {
            TITLE("AWG  %u/%u",i+1,p->count);
            DETAIL("%lu.%03lu Hz",(unsigned long)s->mhz/1000,(unsigned long)s->mhz%1000);
            HINT("OK %s    SAVE Library    MENU %s",row?"Select":aw_live.state==AW_IDLE?"Replay":aw_busy()?"Stop":"Start",aw_busy()?"Modes":"Back");
        } else {
            if (page==EDIT) TITLE("Program  %u/%u",i+1,p->count);
            else TITLE("Trigger / Idle");
            if (step<aw_active->count) {
                char val[24];
                field(val,sizeof val,row,aw_active,&aw_active->step[step]);
                DETAIL("Active %s",val);
            } else DETAIL("New step");
            HINT("L/R Adjust    OK Apply    MENU Cancel");
        }
    }
    if ((page==HOME || (page==EDIT && (row==FREQ || row==DUTY || row==SPEED))) &&
        !invalid && s->warnings) {
        v->warning=1;
        if ((s->warnings&AW_DUTY) && n) {
            unsigned duty=((uint64_t)s->threshold*100+(1ull<<31))>>32;
            HINT("Approx %u%% duty   %u ticks/cycle",duty,n);
        } else HINT("%s   %u ticks/cycle",s->warnings&AW_FAST?"LAB rate":s->warnings&AW_DETAIL?"Detail lost":"Coarse",n);
    }
    if (page==HOME && aw_live.state==AW_ARMED)
        HINT("Waiting   %s   OK Disarm",sources[aw_active->source]);
    if (page==HOME && aw_live.edge) HINT("Scope paused  CH%u %s   %s",aw_active->channel+1,
        aw_active->falling?"fall":"rise",aw_live.state==AW_ARMED?"OK Disarm":"TRIG Stop");
    if (aw_live.pending) HINT("Apply pending");
    if (invalid) { v->warning=1; HINT("Step %u  %s",bad+1,invalid); }
    if (notice) HINT("%s",notice);
    if (aw_live.state==AW_FAULT) {v->warning=1;HINT("Output fault   TRIGGER to clear");}
    epoch++;
}

/* Same four physical cells as the instrument and meter. */
static void keys(const view *v)
{
    const char *labels[4]={NULL,NULL,"Trigger",NULL};
    const char *values[4]={NULL,NULL,"Stop",NULL};
    if (v->page==HOME) {
        labels[0]="Move"; values[0]="Program";
        labels[1]="Select"; values[1]=v->manual && v->running==AW_PLAYING?"Fire":"Points";
        labels[3]="PRM"; values[3]="Trigger";
    } else if (v->page==EDIT || v->page==SETUP) {
        unsigned j=v->sel+v->first;
        if (v->page==EDIT) {
            labels[0]="Move"; values[0]="Next step";
            labels[3]="PRM"; values[3]="Points";
        }
        if (v->page==EDIT ? ((j>=FREQ && j<=PHASE) || j==LENGTH || j==DELAY)
                           : (j==INTERVAL || j==LEVEL || j==IDLE_MV)) {
            labels[1]="Select"; values[1]=v->increment;
        }
    } else if (v->page==POINT) {
        labels[0]="Move"; values[0]="Next";
        if (!v->terminal) {labels[1]="Select"; values[1]="Segment";}
        labels[3]="PRM"; values[3]=v->increment;
    }
    softkey_draw_values(labels,values);
}

void aw_hints(void) {keys(&screen);}

/* Last completed frame, owned only by the display task. Keep text and
 * the two 148-sample traces, never a second RGB framebuffer. */
static view previous;
static theme_id_t last_theme;
void aw_invalidate(void) { previous.page=CLOSED; }

static void text(unsigned x,unsigned y,unsigned w,const char *s,uint16_t fg,uint16_t bg,int align)
{
    const font_t *f=font_string_width(s,&font_medium)<=w?&font_medium:&font_small;
    unsigned pad=(16-f->height)/2;
    if (pad) {
        lcd_fill_rect(x,y,w,pad,bg);
        lcd_fill_rect(x,y+16-pad,w,pad,bg);
    }
    font_draw_string_box(x,y+pad,w,s,fg,bg,f,align);
}

static uint16_t half_tone(uint16_t a,uint16_t b)
{
    return (uint16_t)(((a&0xf7deu)>>1)+((b&0xf7deu)>>1));
}

typedef struct {
    uint8_t top,bottom,ideal,cursor,handle;
} trace_column;

static trace_column segment(const view *v,unsigned x,unsigned h,int *prior)
{
    trace_column c={0};
    if (!v->valid) return c;
    bool edit=v->page==POINT;
    unsigned k=edit?x/2:(x+74)%148;
    int y=4+((edit?v->plot[k]:v->real[k])*(h-10)+127)/255;
    if (edit) {
        if ((x&1) && k<147)
            y=4+((v->plot[k]+v->plot[k+1])*(h-10)+255)/510;
        int dx=(int)x-(int)(v->marker*295u/147);
        c.cursor=dx==0;
        if (dx>=-3 && dx<=3) c.handle=4+(v->level*(h-10)+127)/255;
    } else c.ideal=4+(v->plot[k]*(h-10)+127)/255;
    if (!x) *prior=y;
    c.top=y<*prior?y:*prior;
    c.bottom=(y>*prior?y:*prior)+1;
    *prior=y;
    return c;
}

static void extent(trace_column c,unsigned *lo,unsigned *hi)
{
    if (c.top<*lo) *lo=c.top;
    if (c.bottom>*hi) *hi=c.bottom;
    if (c.ideal && c.ideal<*lo) *lo=c.ideal;
    if (c.ideal>*hi) *hi=c.ideal;
    if (c.handle) {
        if (c.handle-3u<*lo) *lo=c.handle-3u;
        if (c.handle+3u>*hi) *hi=c.handle+3u;
    }
}

/* One bright cycle at x=86..233 with dim context on both sides.
 * Include the OLD trace in the patch so a changed column removes it
 * and restores the underlying grid in a single LCD write. */
static void preview(const view *v,const theme_t *t,bool full)
{
    bool edit=v->page==POINT;
    unsigned top=edit?45:v->page==HOME?36:18;
    unsigned h=edit?100:v->page==HOME?62:80;
    unsigned left=edit?0:74,right=edit?295:222;
    uint16_t col[100],dim=half_tone(t->ch1,t->background);
    int prior=0,old_prior=0;
    full=full || v->noise!=previous.noise || v->valid!=previous.valid;
    for (unsigned x=0;x<296;x++) {
        trace_column c=segment(v,x,h,&prior);
        unsigned lo=0,hi=h-1;
        if (!full) {
            trace_column old=segment(&previous,x,h,&old_prior);
            if (!memcmp(&c,&old,sizeof c)) continue;
            if (c.cursor==old.cursor) {
                lo=h-1; hi=0;
                extent(c,&lo,&hi);
                extent(old,&lo,&hi);
            }
        }
        bool bar=!v->noise && (x==left || x==right);
        uint16_t base=c.cursor?t->highlight:bar?t->highlight:t->background;
        for (unsigned y=lo;y<=hi;y++) col[y]=base;
        if (!bar && !c.cursor) {
            if (!(x%37)) for (unsigned y=(lo+2)/3*3;y<=hi;y+=3) col[y]=t->grid;
            if (!(x%3)) col[h/4]=col[3*h/4]=t->grid;
            col[h/2]=t->grid_center;
        }
        if (v->valid) {
            if (c.ideal) col[c.ideal]=t->text_secondary;
            uint16_t ink=edit || v->noise || (x>=left && x<right)?t->ch1:dim;
            for (unsigned j=c.top;j<=c.bottom;j++) col[j]=ink;
            if (c.handle) for (int j=c.handle-3;j<=c.handle+3;j++) col[j]=t->highlight;
        }
        if (!v->noise) {
            unsigned d=x<148?(x>left?x-left:left-x):(x>right?x-right:right-x);
            if (d<4) for (unsigned y=0;y<4-d;y++) col[y]=col[h-1-y]=t->highlight;
        }
        lcd_blit_rect(12+x,top+lo,1,hi-lo+1,col+lo);
    }
}

static void row_draw(const view *v,unsigned i,bool full,const theme_t *t)
{
    bool home=v->page==HOME, basic=v->page==BASIC;
    unsigned pitch=home || basic?18:25;
    unsigned y=(home || basic?100:46)+pitch*i;
    bool on=i==v->sel;
    uint16_t fill=on?t->highlight:t->status_bar_bg;
    uint16_t ink=t->highlight;
    if ((home && !i) || (basic && i==4))
        ink=v->running==AW_PLAYING?t->success:t->highlight;
    bool repaint=full || on!=(previous.sel==i);
    if (repaint) {
        lcd_fill_rect(6,y,8,pitch-1,fill);
        lcd_fill_rect(302,y,8,pitch-1,fill);
        unsigned dy=(pitch-17)/2;
        if (dy) lcd_fill_rect(14,y,288,dy,fill);
        lcd_fill_rect(14,y+16+dy,288,pitch-17-dy,fill);
    }
    y+=(pitch-17)/2;
    if (repaint || previous.label[i]!=v->label[i])
        text(14,y,126,v->label[i],on?t->background:t->text_primary,fill,FONT_ALIGN_LEFT);
    if (repaint || strcmp(previous.value[i],v->value[i]))
        text(140,y,162,v->value[i],on?t->background:ink,fill,FONT_ALIGN_RIGHT);
}

static void paint(const view *v)
{
    const theme_t *t=theme_get();
    uint16_t bg=t->background,fg=t->text_primary;
    bool full=previous.page!=v->page || last_theme!=theme_get_id();
    bool basic=v->page==BASIC;
    last_theme=theme_get_id();
    if (full) {
        lcd_fill_rect(0,16,6,194,bg);
        lcd_fill_rect(310,16,10,194,bg);
        lcd_fill_rect(6,190,304,20,bg);
        if (!basic) {
            lcd_fill_rect(6,16,304,2,bg);
            lcd_fill_rect(6,18,2,16,bg);
            lcd_fill_rect(127,18,1,16,bg);
            lcd_fill_rect(6,34,304,2,bg);
        }
        if (basic || v->page==HOME || v->page==POINT) {
            unsigned top=basic?16:36, end=v->page==POINT?145:98;
            unsigned start=basic?18:v->page==POINT?45:36;
            if (start>top) lcd_fill_rect(6,top,304,start-top,bg);
            lcd_fill_rect(6,start,6,end-start,bg);
            lcd_fill_rect(308,start,2,end-start,bg);
            if (v->page==POINT) lcd_fill_rect(6,145,304,45,bg);
            else lcd_fill_rect(6,98,304,2,bg);
        } else if (v->page==NAME || v->page==CONFIRM) {
            lcd_fill_rect(6,36,304,154,bg);
        } else {
            lcd_fill_rect(6,36,304,10,bg);
            lcd_fill_rect(6,171,304,19,bg);
        }
    }
    if (!basic) {
        if (full || strcmp(v->title,previous.title))
            text(8,18,119,v->title,fg,bg,FONT_ALIGN_LEFT);
        if (full || strcmp(v->detail,previous.detail))
            text(128,18,184,v->detail,t->highlight,bg,FONT_ALIGN_RIGHT);
    }
    if ((v->page==HOME || basic || v->page==POINT) &&
        (full || v->valid!=previous.valid || v->marker!=previous.marker ||
         v->noise!=previous.noise || v->level!=previous.level ||
         memcmp(v->plot,previous.plot,sizeof v->plot) || memcmp(v->real,previous.real,sizeof v->real)))
        preview(v,t,full);
    if (v->page==POINT) {
        if (full || strcmp(v->value[0],previous.value[0]))
            text(10,149,150,v->value[0],fg,bg,FONT_ALIGN_LEFT);
        if (full || strcmp(v->value[1],previous.value[1]))
            text(162,149,148,v->value[1],t->ch1,bg,FONT_ALIGN_RIGHT);
        if (full) text(4,170,312,"CH1 Add    CH2 Delete    AUTO Bend",fg,bg,FONT_ALIGN_CENTER);
    } else if (v->page==NAME || v->page==CONFIRM) {
        for (unsigned i=0;i<AW_NAME-1;i++) {
            bool cursor=v->page==NAME && v->marker==i;
            if (!full && i!=v->marker && i!=previous.marker && previous.value[0][i]==v->value[0][i]) continue;
            uint16_t fill=cursor?t->highlight:t->status_bar_bg;
            char ch[2]={v->value[0][i],0};
            lcd_fill_rect(17+26*i,83,25,8,fill);
            text(17+26*i,91,25,ch,cursor?bg:fg,fill,FONT_ALIGN_CENTER);
            lcd_fill_rect(17+26*i,107,25,8,fill);
        }
        if (full) text(4,137,312,v->page==NAME?"L/R Position    Up / Down Letter":"Apply this change?",fg,bg,FONT_ALIGN_CENTER);
    } else {
        for (unsigned i=0;i<5;i++) {
            if (full) lcd_fill_rect(6,(basic || v->page==HOME?100+18*i+17:46+25*i+24),304,1,bg);
            row_draw(v,i,full,t);
        }
        if (v->total>5 && (full || v->first!=previous.first)) {
            unsigned y=124*v->first/v->total,h=124*5/v->total;
            if (y) lcd_fill_rect(313,46,3,y,t->grid);
            lcd_fill_rect(313,46+y,3,h,t->highlight);
            if (y+h<124) lcd_fill_rect(313,46+y+h,3,124-y-h,t->grid);
        }
        if (full && v->page==EDIT)
            text(4,173,312,"CH1 Add    CH2 Delete    AUTO Swap",fg,bg,FONT_ALIGN_CENTER);
    }
    if (full || previous.warning!=v->warning || strcmp(previous.hint,v->hint))
        text(4,192,312,v->hint,v->warning?t->warning:t->text_secondary,bg,FONT_ALIGN_CENTER);
    if (full || previous.running!=v->running || previous.manual!=v->manual ||
        previous.terminal!=v->terminal || strcmp(previous.increment,v->increment) ||
        ((v->page==EDIT || v->page==SETUP) && v->first+v->sel!=previous.first+previous.sel)) {
        if (basic) draw_siggen_hints();
        else keys(v);
    }
    if (full || previous.running!=v->running) draw_gen_sign();
    previous=*v;
}

void aw_draw(void)
{
    view v;
    taskENTER_CRITICAL();
    v=screen;
    taskEXIT_CRITICAL();
    if (v.page) paint(&v);
}

void aw_draw_basic(const char *const labels[5],const char *const values[5],const char *hint)
{
    const siggen_config_t *cfg=siggen_get_config();
    view v={.page=BASIC,.sel=255,.valid=1,.noise=cfg->waveform==SIGGEN_NOISE,
            .running=cfg->output_enabled?AW_PLAYING:AW_STOPPED};
    for (unsigned i=0;i<5;i++) {
        v.label[i]=labels[i];
        snprintf(v.value[i],sizeof v.value[i],"%s",values[i]);
    }
    snprintf(v.hint,sizeof v.hint,"%s",hint);
    /* Fixed phase. The old preview advanced a shared phase by 2.5 periods
     * per redraw, inverting the next preview even on an output toggle. */
    static uint16_t codes[296];
    siggen_fill_dac(codes,cfg->waveform==SIGGEN_FULLRECT_SINE?296:148);
    for (unsigned i=0;i<148;i++)
        v.plot[i]=v.real[i]=255-codes[i]*255/4095;
    paint(&v);
}
