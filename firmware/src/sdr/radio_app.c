// Standalone guest. One acquisition owner and one UI/DSP consumer.
// Neither host traffic nor LCD work may wait on the radio producer.
#include "receiver.h"
#include "control.h"
#include "hot.h"
// Optimize the sampling path for speed and the UI for space.
#define RADIO_HOT SDR_HOT __attribute__((optimize("O2")))
#include "menu_paint.h"
#include "softkey.h"
#ifndef RADIO_UI_TEST
#include "shared_mem.h"
#include "app_pair.h"
#ifdef RESIDENT
#include "resident.h"
#include "watchdog.h"
#endif
#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "task.h"
#include "button_scan.h"
#include "lcd.h"
#include "font.h"
#include "fpga.h"
#include "flash_fs.h"
#include "fw_loader.h"
#include "usb_debug.h"
#include "buzzer_pwm.h"
#include "power.h"
#include "battery.h"
#include "power_prompt.h"
#include "power_dialog.h"
#include "arm_math.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

_Static_assert(sizeof(radio_storage)<=SHMEM_POOL_SIZE,"SDR exceeds shared arena");
#endif
enum {HOME, SPECTRUM, AM, SCAN, CLOCK, SETTINGS, RETURN, REFUSED, FM};
static const unsigned menu[]={SPECTRUM,AM,SCAN,CLOCK,FM,SETTINGS,RETURN};
static const char *const names[]={"Radio","Spectrum","AM Radio","Band Scan",
    "Clock","Settings","OpenScope","Switch refused","FM Radio"};
static const unsigned spans[]={50000,10000,2000},steps[]={1,10,100,1000,9000,10000,100000};
static radio_storage *ram;
#ifndef RADIO_UI_TEST
static QueueHandle_t buttons;
static arm_cfft_instance_f32 fft;
static uint8_t scratch[FW_LOADER_SCRATCH_MIN];
static volatile unsigned wr,rd,pout,pin,dropped,produced;
static volatile unsigned peak_queue;
static unsigned peak_step;
static volatile bool sound;
static power_prompt_t shutdown;
static unsigned audio_head,audio_tail,audio_run;
#endif
static volatile unsigned starved;
static volatile bool online,failed,parked,priming;
static volatile uint32_t request,applied;
static unsigned page,selection,frequency=162000,span,step=3,range=2,volume=4,filter=1;
static unsigned dial=105400,fm_step,seek_left,seek_start;
static const unsigned fm_steps[]={100,50,10};
static unsigned picker;
static bool details;
static uint8_t pref_row,pref_choice,pref_notice;
static unsigned cursor=162000,zoom,scan_left,scan_right,center;
static bool snap=true,done,from_scan,redraw,clipped;
static unsigned loss;
static uint32_t last_draw,confirm_ms;
static als_status saved;
static hga_result hungary;
static uint16_t palette[256];
static uint8_t lookup[256];
static bool plot_dirty;
#ifndef RADIO_UI_TEST
static unsigned expect,generation,fft_count,divider;
static detector am;
static float stages[2][4];
static uint32_t clock_samples, recent_count, recent_pos, sample_seq, clip_count, trace_epoch;
static unsigned sample_flags,settling;
static void clock_sample(float i,float q,unsigned flags)
{
    ram->recent[recent_pos]=(als_iq){i,q};
    ram->flags[recent_pos]=flags;
    recent_pos=(recent_pos+1)%1600;
    if(recent_count<1600) ++recent_count;
    clip_count+=!!(flags&1);
    ++sample_seq;
    als_status *s=&ram->clock.out;
    bool had_estimate=s->estimated;
    bool ranking=ram->clock.search.count && ram->clock.search.step<ALS_SEARCH_STEPS;
    uint32_t start=DWT->CYCCNT;
    als_feed(&ram->clock,i,q,flags!=0,xTaskGetTickCount());
    uint32_t elapsed=DWT->CYCCNT-start;
    if(ranking && elapsed>peak_step) peak_step=elapsed;
    if(had_estimate && !s->estimated && !s->verified && !saved.verified)
        memset(&saved,0,sizeof saved);
}
static void capture_snapshot(const radio_block *b, unsigned gap);
static uint64_t integ[2][3],delay[2][3];

#ifdef RS3
bool radio_playing(void) {return sound;}
#endif
uint8_t radio_pcm(void)
{
    if(!sound || pout==pin) {
        if(sound) starved++;
        return 128;
    }
    int sample=ram->pcm[pout];
    pout=(pout+1)&1023;
    return 128+sample;
}

static void mute(void)
{
    sound=false;
    buzzer_pwm_off();
    pin=pout=0;
    memset(&am,0,sizeof am);
}
static RADIO_HOT void audio_push(int16_t v)
{
    unsigned next=(pin+1)&1023;
    if(next==pout) return;
    ram->pcm[pin]=v; __DMB(); pin=next;
    if(!sound && pin>=384) {
        // Start PWM before declaring the AM stream ready.
        buzzer_clip(1000,1000,1,1);
        sound=true;
    }
}
static bool ramp(void)
{
    radio_block b;
    if(!radio_tune(0,0,2)) return false;
    TickType_t start=xTaskGetTickCount();
    unsigned test=0;
    while(test<2 && xTaskGetTickCount()-start<30) {
        if(!radio_read(&b)){vTaskDelay(1);continue;}
        if((b.tag&0xff7fffff)!=test) return false;
        for(int i=0;i<BLOCK_N;i++)
            if(b.data[i].i!=i || b.data[i].q!=(int)test) return false;
        test++;
    }
    return radio_tune(0,0,0) && test==2;
}
static inline unsigned advance(unsigned pos)
{
    return pos+1==(page==FM?96u:32u)?0:pos+1;
}

static inline radio_block *bank(unsigned pos)
{
    return pos<32?&ram->banks[pos]:&ram->extra[pos-32];
}

static RADIO_HOT void capture(void *unused)
{
    radio_block trash;
    unsigned active_range=2;
    online=radio_configure(active_range) && ramp();
    failed=!online;
    parked=true;
    for(;;) {
        uint32_t seq=request;
        if(!online) {parked=true;vTaskDelay(20);continue;}
        if(priming) {vTaskDelay(1);continue;}
        if(applied!=seq) {
            unsigned hz=center,scale=range;
            bool run=hz!=0;
            /* A full display repaint can leave all four old banks owned
             * by the reader. Drain them before sequence zero is generated. */
            if(!radio_tune(0,0,0)) {failed=true;online=false;continue;}
            for(unsigned k=0;k<4 && radio_read(&trash);k++) {}
            if(active_range!=scale) {
                if(!radio_configure(scale)) {failed=true;online=false;continue;}
                active_range=scale;
            }
            if(!radio_tune(hz,seq,run && page==FM ? FM_MODE : run)) {failed=true;online=false;continue;}
            applied=seq;
            parked=!run;
        }
        if(parked) {vTaskDelay(1);continue;}
        unsigned next=advance(wr);
        bool full=next==rd;
        radio_block *b=full?&trash:bank(wr);
        if(!radio_read(b)) {vTaskDelay(1);continue;}
        if((b->tag>>24)!=(applied&255)) continue;
        produced++;
        unsigned size=page==FM?96:32;
        unsigned queued=full ? size-1 : (next>=rd?next-rd:size+next-rd);
        if(queued>peak_queue) peak_queue=queued;
        if(full) dropped++;
        else {__DMB();wr=next;}
    }
}

static void restart_dsp(void)
{
    fft_count=divider=0;
    memset(stages,0,sizeof stages);
    memset(integ,0,sizeof integ);
    memset(delay,0,sizeof delay);
    clock_samples=recent_count=recent_pos=sample_seq=clip_count=sample_flags=0;
    settling=3;
    if(page==CLOCK) hga_gap(&ram->hga);
    if(page==FM) {
        fm_reset(&ram->fm);
        audio_head=audio_tail=0; ++audio_run;
    }
    ++trace_epoch;
    mute();
}
static void tune(unsigned hz)
{
    restart_dsp(); clipped=false;
    taskENTER_CRITICAL();
    rd=wr=0; peak_queue=peak_step=0; center=hz; generation=++request;
    taskEXIT_CRITICAL();
    expect=0;
}

#endif
static void tune_fm(void)
{
    unsigned hz=fm_alias(dial);
    // The producer reserves zero for park. At an exact fold the
    // sidebands overlap, so flag this on screen and use a 1 Hz NCO.
    tune(hz?hz:1);
}

static void seek_next(void)
{
    dial=dial>=FM_MAX ? FM_MIN : (dial/100+1)*100;
    tune_fm();
}

static void seek_toggle(void)
{
    if(seek_left) {seek_left=0; dial=seek_start; tune_fm();}
    else {seek_left=206; seek_start=dial; seek_next();}
}

static void view(unsigned dest)
{
    redraw|=picker!=0;
    picker=0;
    if(page==CLOCK && (ram->clock.out.estimated || ram->clock.out.verified))
        saved=ram->clock.out;
    /* Start the new generation after the expensive full-page paint. */
    priming=true;
    bool reuse_window=page==SPECTRUM || page==SCAN;
    redraw|=page!=dest;
    seek_left=0;
    if(dest==FM && page!=FM) fm_init(&ram->fm);
    if(page!=dest || dest==SETTINGS) {
        details=false;
        pref_row=pref_choice=pref_notice=0;
        redraw=true;
    }
    page=dest; plot_dirty=true;
    if(dest==CLOCK) {
        als_init(&ram->clock);
        hga_init(&ram->hga);
        tune(162000);
    } else if(dest==SPECTRUM || dest==SCAN) {
        plot_data *p=&ram->plot;
        memset(p->rows,0,sizeof p->rows); p->row=0;
        if(!reuse_window) for(int i=0;i<2048;i++) p->window[i]=.5f-.5f*cosf(.003067961576f*i);
        if(dest==SCAN) {
            if(!done) {
                unsigned width=RF_LIMIT>>zoom;
                scan_left=cursor>width/2?cursor-width/2:0;
                if(scan_left>RF_LIMIT-width) scan_left=RF_LIMIT-width;
                scan_right=scan_left+width;
                memset(ram->survey,0,sizeof ram->survey);
            }
            tune(done?0:scan_left+20000);
        } else tune(frequency);
    } else if(dest==FM && radio_wide()) tune_fm();
    else tune(dest==AM?frequency:0);
}
#ifndef RADIO_UI_TEST
static void plot_bin(plot_data *p,unsigned k,unsigned width,uint8_t *row)
{
    float i=p->fft[2*k],q=p->fft[2*k+1];
    float mag=i*i+q*q;
    // 0..120 encodes relative level in dB. Avoid per-bin logf on M4.
    uint32_t bits;
    memcpy(&bits,&mag,4);
    int level=120+((int)(bits>>20)-(127+50)*8)*3/8;
    if(level<1) level=1;
    if(level>120) level=120;
    int offset=(k>=1024?(int)k-2048:(int)k);
    int hz=(int)center+offset*(int)(2*width)/2048;
    if(hz<0 || hz>RF_LIMIT) return;
    unsigned col=(offset+512)*320/1024;
    if(row[col]<level) row[col]=level;
    if(page==SCAN && hz>=(int)scan_left && hz<(int)scan_right)
        survey_add(ram->survey,hz,level);
}
static RADIO_HOT void spectrum(radio_iq x)
{
    unsigned width=page==SCAN?50000:spans[span];
    unsigned dec=50000/width;
    float i=x.i,q=x.q;
    if(dec>1) {
        float a=3.0f/(dec+2);
        for(int j=0;j<4;j++) {
            stages[0][j]+=a*(i-stages[0][j]); i=stages[0][j];
            stages[1][j]+=a*(q-stages[1][j]); q=stages[1][j];
        }
        if(++divider<dec) return;
        divider=0;
    }
    plot_data *p=&ram->plot;
    float window=p->window[fft_count];
    p->fft[2*fft_count]=i*window; p->fft[2*fft_count+1]=q*window;
    if(++fft_count<2048) return;
    fft_count=0;
    arm_cfft_f32(&fft,p->fft,0,1);
    uint8_t *row=p->rows[p->row];
    memset(row,0,320);
    for(int k=-512;k<512;k++) plot_bin(p,k&2047,width,row);
    p->row=(p->row+1)%56; plot_dirty=true;
    if(page==SCAN) {
        if(center+25000>=scan_right) {done=true;tune(0);}
        else tune(center+40000>RF_LIMIT-20000 ? RF_LIMIT-20000 : center+40000);
    }
}
static inline __attribute__((always_inline)) float decimate(int k,int val,bool emit)
{
    // Modular CIC3, R=250. Unsigned arithmetic makes wrap defined.
    uint64_t a=integ[k][0]+(uint64_t)val;
    uint64_t b=integ[k][1]+a;
    uint64_t c=integ[k][2]+b;
    integ[k][0]=a; integ[k][1]=b; integ[k][2]=c;
    if(!emit) return 0;
    for(int j=0;j<3;j++) {
        uint64_t d=c-delay[k][j]; delay[k][j]=c; c=d;
    }
    return (int64_t)c*(1.0f/15625000);
}
static RADIO_HOT void consume(radio_block *b)
{
    if((b->tag>>24)!=(generation&255) || !center) return;
    unsigned gap=radio_gap(b->tag,expect);
    expect=(b->tag+1)&0x7fffff;
    if(gap && page==CLOCK && gap<=64) {
        loss+=gap;
        hga_gap(&ram->hga);
        memset(integ,0,sizeof integ); memset(delay,0,sizeof delay);
        clock_samples+=gap*BLOCK_N;
        while(clock_samples>=250) {
            clock_sample(0,0,2|sample_flags);
            sample_flags=0;
            clock_samples-=250;
        }
        settling=3;
    } else if(gap) {
        loss+=gap;
        restart_dsp();
        if(page==CLOCK) {
            als_reacquire(&ram->clock);
        }
    }
    capture_snapshot(b,gap);
    bool clip=b->tag&0x800000;
    clipped|=clip;
    unsigned start=DWT->CYCCNT;
    uint32_t block_ms=page==CLOCK?xTaskGetTickCount():0;
    for(int j=0;j<BLOCK_N;j++) {
        radio_iq x=b->data[j];
        if(page==CLOCK) {
            hga_feed(&ram->hga,&hungary,x.i,x.q,block_ms);
            sample_flags|=clip;
            bool emit=++clock_samples==250;
            float i=decimate(0,x.i,emit),q=decimate(1,x.q,emit);
            if(emit) {
                clock_sample(i,q,sample_flags|(settling?2u:0u));
                if(settling) settling--;
                clock_samples=sample_flags=0;
            }
        } else if(page==FM) {
            fm_state *f=&ram->fm;
            int16_t pcm;
            if(fm_sample(f,x,volume,&pcm)) {
                ram->audio[audio_head++&(FM_RING-1)]=seek_left?0:pcm;
                if(audio_head-audio_tail>FM_RING) audio_tail=audio_head-FM_RING;
            }
            if(seek_left && f->windows>=8) {
                if(f->quality>=5) seek_left=0;
                else {
                    if(--seek_left) seek_next();
                    else {dial=seek_start; tune_fm();}
                    break;
                }
            }
        } else if(page==AM) {
            int16_t pcm;
            if(volume && demod(&am,x,filter,volume,&pcm)) audio_push(pcm);
        }
        else if(page==SCAN || page==SPECTRUM) {
            unsigned g=generation;
            spectrum(x);
            if(g!=generation) break;
        }
    }
    if(page==FM) {
        unsigned elapsed=DWT->CYCCNT-start;
        if(elapsed>peak_step) peak_step=elapsed;
    }
}

#endif
// Illustrate live data on a fixed 320 by 240 grid, using opaque text boxes
// and one RGB565 scanline of scratch rather than a second framebuffer.
#include "theme.h"
static const theme_t *radio_theme;
#define BG (radio_theme->background)
#define PANEL (radio_theme->status_bar_bg)
#define INK (radio_theme->text_primary)
#define DIM (radio_theme->text_secondary)
#define ACCENT (radio_theme->highlight)
#define LIVE (radio_theme->success)
#define WARN (radio_theme->warning)
/* Redrawing all eight text rows can stall the DSP consumer for longer
 * than the input ring. Compare the full label and colour on dynamic pages. */
static struct {unsigned y,color; char label[64];} labels[10];
static void label(unsigned y,const char *s,unsigned color,const font_t *font)
{
    if(strlen(s)<sizeof labels[0].label) {
        for(unsigned i=0;i<10;i++) {
            if(labels[i].y && labels[i].y!=y) continue;
            if(labels[i].y==y && labels[i].color==color && !strcmp(labels[i].label,s)) return;
            labels[i].y=y; labels[i].color=color;
            strcpy(labels[i].label,s);
            break;
        }
    }
    font_draw_string_box(0,y,320,s,color,BG,font,FONT_ALIGN_CENTER);
}
static void textrow(unsigned y,const char *s,unsigned color) {
    label(y,s,color,&font_medium);
}
static void frequency_row(unsigned hz) {
    char b[48];
    snprintf(b,sizeof b,"%lu.%03lu kHz",(unsigned long)(hz/1000),(unsigned long)(hz%1000));
    label(30,b,INK,&font_large);
}
/* 0..120 are the FFT's plotted levels. Reserve a second ramp
 * for a thin trace edge so low peaks remain visible in every theme. */
enum { P_GRID=121, P_BG, P_CENTER, P_CURSOR, P_EDGE };
static void init_palette(void)
{
    for(unsigned v=0;v<=120;v++) {
        uint16_t heat=theme_heat(v*255u/120u);
        palette[v]=heat;
        /* Average RGB565 channels independently, with no carry between them. */
        palette[P_EDGE+v]=(heat & INK)+(((heat ^ INK) & 0xf7deu)>>1);
    }
    palette[P_GRID]=PANEL; palette[P_BG]=BG;
    palette[P_CENTER]=radio_theme->grid_center; palette[P_CURSOR]=ACCENT;
    lcd_index_palette(palette,lookup);
}
static RADIO_HOT void graph(void)
{
    plot_data *p=&ram->plot;
    uint8_t row[320];
    uint8_t heights[320];
    if(page==SCAN) {
        memset(heights,0,sizeof heights);
        for(unsigned j=0;j<SURVEY_N;j++) {
            peak b=ram->survey[j];
            unsigned f=survey_freq(b.bin);
            if(f>=scan_left && f<scan_right) {
                unsigned k=(f-scan_left)*320u/(scan_right-scan_left);
                if(heights[k]<b.level) heights[k]=b.level;
            }
        }
    } else memcpy(heights,p->rows[(p->row+55)%56],320);
    unsigned height=page==SCAN?120:64;
    unsigned mark=page==SCAN?(cursor-scan_left)*319u/(scan_right-scan_left):160;
    for(unsigned y=0;y<height;y++) {
        unsigned threshold=(height-1-y)*120;
        for(unsigned x=0;x<320;x++) {
            unsigned level=heights[x],scaled=level*height;
            unsigned c=(x%40==0||y%20==0)?P_GRID:P_BG;
            if(x==mark && (y&4)) c=P_CENTER;
            if(!threshold || scaled>threshold) {
                /* The base of each column meets the newest waterfall row
                 * at precisely the same color, even under the center line. */
                c=level;
                if(threshold && scaled<=threshold+120) c+=P_EDGE;
            }
            row[x]=c;
        }
        if(page==SCAN) row[mark]=P_CURSOR;
        lcd_index_rows(y+60,1,row,palette,lookup);
    }
    if(page==SPECTRUM) for(unsigned y=0;y<56;y++)
        lcd_index_rows(124+y,1,p->rows[(p->row+55-y)%56],palette,lookup);
}
/* A missing field never becomes a zero. Do not extrapolate an hour
 * through unknown minutes, or a date through an unknown midnight. */
static als_date clock_text(const als_status *s,const als_status *d,uint32_t now,char *time,char *date)
{
    unsigned age=(now-d->updated)/1000;
    als_date t=d->date;
    bool minute=d->confidence[0],hour=d->confidence[1],day=d->confidence[2];
    bool second=minute||hour||day;
    if(second) {
        if(!minute && now-d->evidence[1]>=60000u) hour=false;
        if((!minute || !hour) && now-d->evidence[2]>=60000u) day=false;
        second=minute||hour||day;
        als_advance(&t,age);
    }
    if(s && s->aligned) {t.second=((ram->clock.tick+ram->clock.offset)/80)%60; second=true;}
    snprintf(time,16,"%02d:%02d:%02d",t.hour,t.minute,t.second);
    if(!hour) time[0]=time[1]='-';
    if(!minute) time[3]=time[4]='-';
    if(!second) time[6]=time[7]='-';
    if(day) snprintf(date,16,"%04d-%02d-%02d",t.year,t.month,t.day);
    else strcpy(date,"----------");
    return t;
}
static void hga_text(char *b,uint32_t now)
{
    if(!hungary.accepted) {strcpy(b,"----------   --:--:--");return;}
    als_date t=hungary.date;
    als_advance(&t,(now-hungary.updated)/1000);
    snprintf(b,48,"%04d-%02d-%02d   %02d:%02d:%02d",
             t.year,t.month,t.day,t.hour,t.minute,t.second);
}
// One cached status per source. Bars show decoder progress, not RF power.
static unsigned clock_icons[2];
static const char *clock_status[2];
static void clock_header(unsigned row,const char *status,unsigned bars,unsigned color)
{
    unsigned y=34+row*94;
    unsigned key=bars+(color<<4);
    if(clock_icons[row]==key && clock_status[row]==status) return;
    clock_status[row]=status;
    clock_icons[row]=key;
    font_draw_string_box(10,y,150,row?"HGA22   135.6 kHz":"ALS162   162 kHz",
                         ACCENT,BG,&font_medium,FONT_ALIGN_LEFT);
    font_draw_string_box(162,y+2,119,status,color,BG,&font_small,FONT_ALIGN_RIGHT);
    for(unsigned j=0;j<3;j++)
        lcd_fill_rect(289+7*j,y+11-4*j,5,4+4*j,j<bars?color:PANEL);
}
static void show_clock(uint32_t now)
{
    als_status *s=&ram->clock.out;
    als_status *d=(s->estimated||s->verified)?s:&saved;
    char b[48],calendar[16];
    als_date date=clock_text(s,d,now,b,calendar);
    bool live=d==s && s->carrier && s->aligned && now-d->updated<65000;
    bool known=d->verified||d->estimated;
    const char *status=live?(d->verified?"Verified":"Estimated"):
        known?"Holdover":s->aligned?"Seconds only":s->carrier?"Carrier":"Searching";
    clock_header(0,status,live?3:s->aligned?2:s->carrier?1:0,
                 live&&d->verified?LIVE:known||s->aligned?ACCENT:s->carrier?INK:DIM);
    label(58,b,live&&d->verified?LIVE:known?ACCENT:INK,&font_large);
    snprintf(b,sizeof b,"%s  %s",calendar,d->verified?(date.summer?"CEST":"CET"):"");
    textrow(88,b,INK);

    bool fresh=hungary.accepted && now-hungary.updated<25000;
    unsigned count=ram->hga.count;
    clock_header(1,fresh?"Checked":hungary.accepted?"Holdover":
                 count==3?"Retrying":count==2?"2 / 3":count?"1 / 3":"Searching",
                 fresh?3:hungary.accepted?0:count,
                 fresh?LIVE:hungary.accepted||count==3?ACCENT:count?INK:DIM);
    hga_text(b,now);
    label(157,b,!hungary.accepted?INK:fresh?LIVE:ACCENT,&font_large);
    textrow(187,hungary.accepted?(hungary.date.summer?"CEST":"CET"):"",DIM);
}
#include "radio_controls.inc"
#include "radio_settings.inc"

/* Static scale ticks, moving pointer on its own strip. Only the pointer
 * changes while seeking. AM ticks are 250 kHz, FM ticks are 500 kHz. */
static unsigned painted_volume,painted_dial;
static void tuning_scale(void)
{
    bool fm=page==FM;
    unsigned ticks=fm?41:25;
    unsigned pos=14+(fm?(dial-FM_MIN)*292/(FM_MAX-FM_MIN):frequency*292/RF_LIMIT);
    if(painted_dial==pos) return;
    if(!painted_dial) {
        lcd_fill_rect(14,72,293,1,DIM);
        for(unsigned i=0;i<=ticks;i++) {
            unsigned h=i==ticks || i%5==0?10:5;
            lcd_fill_rect(14+i*292/ticks,72-h,1,h,DIM);
        }
        font_draw_string(12,82,fm?"87.5 MHz":"0 kHz",DIM,BG,&font_small);
        font_draw_string_right(308,82,fm?"108 MHz":"6250 kHz",DIM,BG,&font_small);
    } else lcd_fill_rect(painted_dial-4,73,9,6,BG);
    for(unsigned i=0;i<5;i++) lcd_fill_rect(pos-i,73+i,2*i+1,1,ACCENT);
    painted_dial=pos;
}

static void volume_meter(void)
{
    if(painted_volume==volume) return;
    if(painted_volume==255) font_draw_string(14,180,"Volume",INK,BG,&font_small);
    for(unsigned i=0;i<10;i++)
        lcd_fill_rect(69+24*i,182,21,9,i<volume?ACCENT:radio_theme->grid);
    painted_volume=volume;
}
static void show_fm(void)
{
    fm_state *f=&ram->fm;
    char b[48];
    snprintf(b,sizeof b,"%u.%02u MHz",dial/1000,dial/10%100);
    label(30,b,INK,&font_large);
    snprintf(b,sizeof b,"Alias %u kHz   /   CH1",fm_alias(dial)/1000);
    textrow(99,b,DIM);
    bool edge=center<100000 || center>RF_LIMIT-100000;
    textrow(122,seek_left?"Seeking stereo pilot...":edge?"Band fold / overlap":
        f->quality>=5?"Stereo pilot  /  USB mono":"USB mono  /  No pilot",
        seek_left?ACCENT:edge?WARN:f->quality>=5?LIVE:ACCENT);
    if(f->pi) snprintf(b,sizeof b,"PI %04X    %s",f->pi,f->confirmed==15?f->ps:"RDS");
    else snprintf(b,sizeof b,"Level %u    %s",f->level,clipped?"Clip!":"");
    textrow(145,b,f->pi?LIVE:clipped?WARN:INK);
    tuning_scale();
    volume_meter();
}

#if defined(RS3) || defined(RADIO_UI_TEST)
static void radio_battery(bool force)
{
    battery_info_t bat=battery_info();
    battery_runtime_t run=battery_runtime();
    unsigned minutes=bat.mv && !bat.usb && bat.state==BAT_IDLE && !bat.low &&
                     run.state==RUN_ESTIMATE ? run.minutes : 0;
    bool charging=bat.state==BAT_CHARGING;
    bool low=battery_is_critical();
    static uint32_t previous;
    uint32_t key=minutes<<16 | bat.pct | (!!bat.mv<<8) | (charging<<9) | (low<<10);
    if(!force && previous==key) return;
    previous=key;

    char time[12]="",label[8];
    if(minutes>=6000) snprintf(time,sizeof time,"%uh",minutes/60);
    else if(minutes) snprintf(time,sizeof time,"%uh%02umin",minutes/60,minutes%60);
    if(low) strcpy(label,"LOW");
    else if(!bat.mv && !bat.pct) strcpy(label,"--");
    else snprintf(label,sizeof label,"%u%%",bat.pct);
    unsigned color=low ? WARN : !bat.mv ? DIM : bat.pct<=15 ? WARN : bat.pct<=30 ? ACCENT : LIVE;
    font_draw_string_box(227,2,60,time,INK,PANEL,&font_small,FONT_ALIGN_CENTER);
    font_draw_string_box(287,2,33,label,color,PANEL,&font_small,FONT_ALIGN_CENTER);
    lcd_fill_rect(289,15,29,1,PANEL);
    unsigned fill=(battery_fill(bat.pct)*29+50)/100;
    if(fill) lcd_fill_rect(289,15,fill,1,charging?ACCENT:color);
}
#endif

static void header(void)
{
    lcd_fill_rect(0,0,LCD_WIDTH,17,PANEL);
    font_draw_string(5,2,"OpenScope",ACCENT,PANEL,&font_small);
#if defined(RS3) || defined(RADIO_UI_TEST)
    font_draw_string(76,2,"SDR",LIVE,PANEL,&font_small);
    font_draw_string(107,2,names[page],INK,PANEL,&font_small);
    radio_battery(true);
#else
    font_draw_string_center(160,2,"SDR",LIVE,PANEL,&font_small);
    font_draw_string_right(314,2,names[page],INK,PANEL,&font_small);
#endif
}

static void navigation(const char *left,const char *right)
{
    lcd_fill_rect(0,SOFTKEY_BAR_Y,320,SOFTKEY_BAR_H,PANEL);
    if(page==HOME) font_draw_string(14,219,"Arrows   Navigate",INK,PANEL,&font_small);
    else font_draw_string(14,219,left,INK,PANEL,&font_small);
    if(picker)
        font_draw_string_center(160,219,"Arrows   Navigate",INK,PANEL,&font_small);
    font_draw_string_right(306,219,right,INK,PANEL,&font_small);
}

static void render(uint32_t now)
{
    char b[64];
#ifdef RS3
    if(sys_panel.open) {system_draw(); radio_battery(true); return;}
#endif
#if defined(RS3) || defined(RADIO_UI_TEST)
    if(!redraw) radio_battery(false);
#endif
    if(redraw) {
        radio_list.title=NULL;
        tiles_drawn=painted_volume=255;
        bar_state=painted_dial=0;
        clock_icons[0]=clock_icons[1]=0;
        memset(labels,0,sizeof labels);
        lcd_fill_rect(0,17,320,SOFTKEY_BAR_Y-17,BG);
        header();
        if(picker || page==HOME) {
            font_draw_string(6,21,picker?titles[picker]:"Select app",INK,BG,&font_medium);
            navigation(picker?"MENU   Cancel":"","OK   Select");
            if(picker) font_draw_string_right(313,23,
                value_text(picker,setting(picker),b),ACCENT,BG,&font_small);
        } else if(page==RETURN) {
            navigation("MENU   Cancel","OK   Confirm");
        } else if(page==CLOCK && !details) lcd_fill_rect(10,115,300,1,PANEL);
        redraw=false;
    }
    if(picker || page==HOME) {
        draw_tiles();
        if(!picker) {
            static unsigned status;
            unsigned state=failed?3:online?2:1;
            if(state!=status || !bar_state) {
                font_draw_string_box(126,23,187,failed?"FPGA offline":online?"CH1   /   AC coupled":"Checking receiver...",
                    failed?WARN:online?LIVE:DIM,BG,&font_small,FONT_ALIGN_RIGHT);
                status=state; bar_state=1;
            }
        }
        return;
    }
    if(page==SETTINGS && !details) {
        settings_list(&radio_list,"Radio settings",radio_row,RADIO_ROWS,pref_row,
                      RADIO_SAVE,pref_choice,pref_notice);
        return;
    }
    if(page!=RETURN && page!=SETTINGS) radio_bar();
    if(page==RETURN || page==REFUSED) {
#ifdef RESIDENT
        textrow(58,page==RETURN?"Start OpenScope?":"OpenScope unavailable",ACCENT);
        textrow(98,"Remove antenna and all leads",INK);
        textrow(127,"Restarts into OpenScope",INK);
#else
        textrow(58,page==RETURN?"Install OpenScope?":"Check both firmware caches",ACCENT);
        textrow(98,"Remove antenna and all leads",INK);
        textrow(127,"Rewrites flash and restarts",INK);
        textrow(156,"Keep power connected",ACCENT);
#endif
    } else if(page==CLOCK) {
        if(!details) show_clock(now);
        else {
            als_status *s=&ram->clock.out;
            textrow(34,"ALS162    /    162 kHz",ACCENT);
            snprintf(b,sizeof b,"Frames %u     Parity errors %u",s->frames,s->parity_errors);
            textrow(62,b,INK);
            textrow(106,"HGA22    /    135.6 kHz",ACCENT);
            snprintf(b,sizeof b,"Bursts %u     Accepted %u",hungary.bursts,hungary.accepted);
            textrow(134,b,INK);
            snprintf(b,sizeof b,"Lost blocks   %u",loss);
            textrow(176,b,DIM);
        }
    } else if(page==FM) {
        if(radio_wide()) show_fm();
        else textrow(90,"Update SDR FPGA for FM",WARN);
    } else if(page==SETTINGS) {
        textrow(42,"CH1   /   AC coupled",ACCENT);
        snprintf(b,sizeof b,"Lost blocks    %u",loss);
        textrow(92,b,INK);
        snprintf(b,sizeof b,"Audio misses    %u",starved);
        textrow(122,b,INK);
        textrow(185,"MENU    Back",DIM);
    } else {
        frequency_row(page==SCAN?cursor:frequency);
        if(page==AM) {
            tuning_scale();
            snprintf(b,sizeof b,"CH1    /    %s filter",filters[filter]);
            textrow(108,b,ACCENT);
            textrow(138,clipped?"Input clipped":volume?"Speaker on":"Muted",clipped?WARN:INK);
            volume_meter();
        } else {
            if(plot_dirty) {graph();plot_dirty=false;}
            if(page==SCAN)
                snprintf(b,sizeof b,"%s   %u - %u kHz",done?"Done":"Sweep",scan_left/1000,scan_right/1000);
            else {
                unsigned half=spans[span]/2000;
                snprintf(b,sizeof b,"-%u kHz       %s       +%u kHz",half,clipped?"Clip!":"CH1",half);
            }
            textrow(187,b,clipped?WARN:INK);
        }
    }
}
static unsigned clamp(int n,int max) {return n<0?0:n>max?max:n;}
static void action(unsigned key,uint32_t now)
{
    int dx=(key==BTN_RIGHT)-(key==BTN_LEFT),dy=(key==BTN_UP)-(key==BTN_DOWN);
    int slot=softkey_slot_for_button(key);
#ifdef RS3
    rs_key_sound(key);
    if(sys_panel.open) {
        system_key(key);
        radio_theme=theme_get();
        redraw=true;
        return;
    }
    if(key==BTN_SAVE && page==HOME) {system_open();return;}
#endif
    if(page==SETTINGS) radio_settings_key(key,dy);
    else if(picker) picker_key(key,dx,dy);
    else if(slot>=0 && page!=HOME && page!=RETURN) panel_key(key_at(slot));
    else if(key==BTN_MENU) {
        if(from_scan && (page==SPECTRUM||page==AM)) {from_scan=false;view(SCAN);}
        else view(HOME);
    } else if(page==HOME) {
        if(dx && selection<6) selection^=1;
        if(dy) {
            if(selection==6) selection=dy>0?4:0;
            else if((dy>0 && selection<2)||(dy<0 && selection>=4)) selection=6;
            else selection-=2*dy;
        }
        unsigned dest=menu[selection];
        if(key==BTN_OK && (online||dest==SETTINGS||dest==RETURN)) {
            done=false; from_scan=false;
            if(dest==SCAN) {cursor=frequency;zoom=0;}
            view(dest);
            confirm_ms=now;
        }
    } else if(page==RETURN && key==BTN_OK && now-confirm_ms>200 && now-confirm_ms<30000) {
        if(parked && (applied==request || failed)) {
#ifdef RESIDENT
            mute();
            textrow(186,"Starting OpenScope...",ACCENT);
#else
            textrow(186,"Checking images...",ACCENT);
#endif
            (void)app_switch();
            view(REFUSED);
        }
    } else if(page==SCAN) {
        if(dx) {
            unsigned step_hz=(scan_right-scan_left)/320;
            int x=(int)cursor+dx*(int)step_hz;
            cursor=x<(int)scan_left?scan_left:x>=(int)scan_right?scan_right-1:(unsigned)x;
        }
        if(dy) {zoom=clamp((int)zoom+dy,7);done=false;view(SCAN);}
        if(key==BTN_OK) tune_cursor();
    } else if(page==FM && radio_wide()) {
        if(key==BTN_OK) fm_step=(fm_step+1)%3;
        if(dx) {
            int next=(int)dial+dx*(int)fm_steps[fm_step];
            dial=next<FM_MIN?FM_MAX:next>FM_MAX?FM_MIN:next;
            seek_left=0; tune_fm();
        }
        if(dy) {volume=clamp((int)volume+dy,10); if(!volume) mute();}
    } else if(page==AM||page==SPECTRUM) {
        if(key==BTN_OK) step=(step+1)%7;
        if(dx) {
            frequency=clamp((int)frequency+dx*(int)steps[step],RF_LIMIT-1);
            if(!frequency) frequency=1;
            view(page);
        }
        if(page==AM) {
            volume=clamp((int)volume+dy,10);
            if(!volume) mute();
        } else if(dy) {span=clamp((int)span+dy,2);view(page);}

    }
    plot_dirty=true; last_draw=now-1000;
}

#ifndef RADIO_UI_TEST
#include "remote.inc"
static void display(void *unused)
{
    init_palette();
    button_scan_init(buttons);
    button_scan_start();
#ifdef RESIDENT
    if(rs_request()==RS_TRIAL) view(CLOCK);
#endif
    uint16_t held=0;
    unsigned painted_power=0;
    uint32_t due=0,usb_tick=0;
    redraw=true;
    for(;;) {
        key_event_t e;
        uint32_t now=xTaskGetTickCount();
#ifdef RESIDENT
        if(rs_request()==RS_TRIAL) {
            if(online && key_scans>40 && produced>10 && recent_count>4) rs_reset(RS_PASSED);
            if(failed || now>1800) rs_reset(RS_NORMAL);
        }
#endif
        if(button_scan_recover(&held)) {view(HOME);shutdown=(power_prompt_t){0};}
        while(xQueueReceive(buttons,&e,0)==pdTRUE) {
#ifdef RS3
            if(e.tap && e.tap!=BTN_POWER && !shutdown.open && !held && page!=RETURN)
                action(e.tap,now);
#endif
            if(e.tap) continue;
            uint16_t pressed=e.held & ~held;
            held=e.held;
            if(shutdown.open || (pressed==KEY(BTN_POWER) && held==pressed)) {
                if(power_prompt_step(&shutdown,&e,now,false)) {mute();power_off();}
                due=now+350;
                continue;
            }
            if(!e.blocked && pressed==held && held && !(held&(held-1))) {
                unsigned k=__builtin_ctz(held);
                if(page!=RETURN || k==BTN_MENU || (int32_t)(e.ms-confirm_ms)>0)
                    action(k,now);
            }
            due=now+350;
        }
        now=xTaskGetTickCount();
        if(shutdown.open && power_prompt_step(&shutdown,NULL,now,power_button_held())) {
            mute();power_off();
        }
#ifdef RS3
        static unsigned last_battery;
        unsigned periods=(now-last_battery)/pdMS_TO_TICKS(1000);
        if(periods) {
            last_battery+=periods*pdMS_TO_TICKS(1000);
            battery_update(periods);
            if(battery_shutdown_due()) { mute(); power_off(); }
        }
#endif
        service_remote(now,held);
        if(page==RETURN && now-confirm_ms>=30000) view(HOME);
        if(!shutdown.open && !picker && (int32_t)(now-due)>=0 && page!=HOME && page!=SETTINGS &&
           (held==KEY(BTN_LEFT)||held==KEY(BTN_RIGHT))) {
            action(__builtin_ctz(held),now); due=now+80;
        }
        for(unsigned i=0;i<16 && rd!=wr;i++) {
            unsigned index=rd,seq=generation;
            __DMB(); consume(bank(index));
            if(seq==generation && rd==index) {__DMB();rd=advance(index);}
        }
        bool plot=!picker && (page==SPECTRUM||page==SCAN);
        bool snapshot=remote.state==READY && remote.bytes;
        unsigned prompt=power_prompt_view(&shutdown,now);
        if(prompt!=painted_power) {
            if(prompt) power_dialog_draw(prompt,painted_power);
            else redraw=plot_dirty=true;
            painted_power=prompt;
        }
        if(!prompt && (priming || redraw || (!snapshot && ((plot && plot_dirty && now-last_draw>=40u &&
                   ((wr-rd)&31)<12) || now-last_draw>=(page==FM?600u:250u))))) {
            render(xTaskGetTickCount()); last_draw=xTaskGetTickCount(); priming=false;
        }
        /* A busy spectrum can keep the ring populated indefinitely. Give
         * CDC a bounded turn even before it has parsed the next command. */
        if(rd==wr || (page!=FM && now-usb_tick>=8u)) {
            usb_tick=now;
            vTaskDelay(1);
        }
    }
}

void radio_start(void)
{
    radio_preferences_load();
    radio_theme=theme_get();
#ifdef RESIDENT
    if(rs_request()==RS_TRIAL) watchdog_init();
#endif
    CoreDebug->DEMCR|=CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL|=DWT_CTRL_CYCCNTENA_Msk;
#ifndef RS3
    ram=(radio_storage*)shared_mem_acquire(SHMEM_OWNER_SDR);
#endif
    lcd_fill_rect(0,0,320,240,BG);
    textrow(110,"Starting receiver...",ACCENT);
    GPIOB->scr=1u<<8;
    (void)flash_fs_init();
    (void)flash_fs_load_factory_cal();
    fw_loader_attach_scratch(scratch,sizeof scratch);
    usb_debug_init();
    fpga_init();
#ifdef RS3
    ram=(radio_storage*)shared_mem_acquire(SHMEM_OWNER_SDR);
#endif
    buzzer_pwm_init();
    buttons=xQueueCreate(16,sizeof(key_event_t));
    if(!ram || !buttons || arm_cfft_init_f32(&fft,2048)!=ARM_MATH_SUCCESS ||
       xTaskCreate(capture,"radio",768,NULL,4,NULL)!=pdPASS ||
       xTaskCreate(display,"screen",1536,NULL,2,NULL)!=pdPASS ||
       xTaskCreate(console,"cdc",1024,NULL,2,NULL)!=pdPASS) {
        textrow(110,"Receiver init failed",WARN);
        return;
    }
    vTaskStartScheduler();
}
#endif
