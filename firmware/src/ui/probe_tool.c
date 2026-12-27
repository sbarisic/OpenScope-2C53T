#include "probe_tool.h"
#include "presenter.h"
#include <stdlib.h>
#include "instrument_menu.h"
#include "scope_state.h"
#include "fpga.h"
#include "signal_gen.h"
#include "awg_output.h"
#include "theme.h"
#include "font.h"
#include "lcd.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>

/* Keys own the hardware. The display task only reads committed captures. */
enum { CLOSED, READY, LIVE, BUSY, RETRY, RESTORE };
static volatile uint8_t page,channel,revision;
static uint32_t settle;
static siggen_config_t prior;

bool probe_active(void) { return page!=CLOSED; }
void probe_invalidate(void) { ++revision; }
void probe_open(unsigned ch)
{
    channel=ch;
    page=READY;
    revision++;
}

static void stop(void)
{
    siggen_enable(false);
    siggen_init(&prior);
    page=fpga_probe_setup(-1)?READY:RESTORE;
}

bool probe_close(void)
{
    if (page==LIVE || page==RESTORE) stop();
    if (page!=RESTORE) page=CLOSED;
    revision++;
    return page==CLOSED;
}

void probe_key(button_id_t k)
{
    if (k==BTN_MENU) {
        if (probe_close()) menu_tools(channel);
        return;
    }
    if (k==BTN_OK) {
        if (page==LIVE || page==RESTORE) stop();
        else if (aw_busy() || aw_library_busy() || gen_fsk_active() ||
                 siggen_get_config()->output_enabled) page=BUSY;
        else if (!fpga_probe_setup(channel)) page=RETRY;
        else {
            prior=*siggen_get_config();
            const siggen_config_t square={SIGGEN_SQUARE,1000,3.3f,0,50,false};
            siggen_init(&square);
            siggen_enable(true);
            settle=xTaskGetTickCount()+150;
            page=LIVE;
        }
    } else if ((k==BTN_CH1 || k==BTN_CH2) && page!=RESTORE) {
        unsigned ch=k==BTN_CH2;
        if (channel==ch) return;
        if (page==LIVE && !fpga_apply_trigger_source(ch)) return;
        if (page==LIVE) scope_state_get()->trigger.source=ch;
        channel=ch;
        settle=xTaskGetTickCount()+100;
    } else return;
    revision++;
}

static void trace(const uint8_t *x,probe_fit_t f,unsigned ch,const theme_t *t)
{
    int prev=-1;
    for (int i=0;i<300;i++) {
        uint16_t col[96];
        for (int y=0;y<96;y++) {
            bool target=(y==23 || y==72) && (i%6<3);
            col[y]=target?t->text_secondary:(!(i%25) || !((y+1)%24))?t->grid:t->background;
        }
        if (f.edge) {
            /* Normalize to the measured late levels. Keep headroom on
             * both sides for overshoot. Each column is one real sample. */
            int y=72-49*(x[f.edge-25+i]-f.low)/(f.high-f.low);
            y=y<0?0:y>95?95:y;
            if (prev<0) prev=y;
            for (int j=prev<y?prev:y;j<=(prev>y?prev:y);j++) col[j]=ch?t->ch2:t->ch1;
            prev=y;
        }
        lcd_blit_rect(10+i,45,1,96,col);
    }
}

void probe_draw(uint32_t now)
{
    static unsigned drawn=256;
    static uint32_t last,last_id;
    static int errors[4];
    static unsigned head,count;
    unsigned stamp=revision,p=page,ch=channel;
    bool fresh=drawn!=stamp;
    if (!fresh && (p!=LIVE || now-last<100)) return;
    drawn=stamp;
    last=now;
    const theme_t *t=theme_get();
    unsigned bg=t->background,bar=t->status_bar_bg,ink=t->text_primary;
    if (fresh) {
        count=head=0;
        lcd_fill_rect(0,0,320,240,bg);
        lcd_fill_rect(0,0,320,22,bar);
        font_draw_string(7,3,ch?"CH2   Probe compensation":"CH1   Probe compensation",t->highlight,bar,&font_medium);
        font_draw_string_right(313,5,p==LIVE?"GEN ON":"TOOLSET",p==LIVE?t->success:t->text_secondary,bar,&font_small);
        lcd_fill_rect(0,210,320,30,bar);
        font_draw_string_center(160,218,p==LIVE?"CH1 / CH2   Select    OK  Stop    MENU  Exit":
            p==RESTORE?"MENU  Retry restore":
            "MENU  Back     CH1 / CH2     OK  Start",ink,bar,&font_small);
        if (p!=LIVE) {
            font_draw_string_center(160,48,"Set the probe to 10x",ink,bg,&font_medium);
            font_draw_string_center(160,76,"Tip to GEN   /   Clip to GND",ink,bg,&font_medium);
            font_draw_string_center(160,105,"Disconnect other circuits",t->highlight,bg,&font_medium);
            font_draw_string_center(160,148,"1 kHz square    50%    3.3 Vpp",t->text_secondary,bg,&font_medium);
            font_draw_string_center(160,182,p==RESTORE?"GEN off. MENU to retry restore":
                p==BUSY?"Stop GEN before starting":p==RETRY?"Setup failed. OK to retry":"OK to enable generator",
                p==READY?t->highlight:t->warning,bg,&font_medium);
            return;
        }
        font_draw_string_center(160,26,"10x    /    1 kHz square    /    250 kS/s",t->text_secondary,bg,&font_small);
        font_draw_string_center(160,192,"Edge error    /    Target 0.00%",t->text_secondary,bg,&font_small);
    }
    const uint8_t *x=probe_trace(ch,settle,now);
    probe_fit_t f;
    probe_result_t r=probe_measure(x,&f);
    trace(x,f,ch,t);
    static const char *const msg[]={"Check tip and ground","Clipped - check 10x","Check square wave",
        "Rounded - increase C","Overshoot - reduce C","Flat within 4%"};
    /* Average four distinct snapshots at 10 Hz. Never carry the previous
     * probe, an old reading after clipping, or repeated USB frames forward. */
    char buf[24]="--";
    if (f.edge) {
        uint32_t id=display_capture_id();
        if (!count || last_id!=id) {
            last_id=id;
            errors[head]=f.error_bp;
            head=(head+1)%4;
            if (count<4) ++count;
        }
        int sum=0;
        for (unsigned i=0;i<count;i++) sum+=errors[i];
        int bp=(abs(sum)+(int)count/2)/(int)count;
        r=bp<=400?PROBE_FLAT:sum<0?PROBE_LOW:PROBE_HIGH;
        snprintf(buf,sizeof buf,"%s%d.%02d%%",!bp?"":sum<0?"-":"+",bp/100,bp%100);
    } else count=head=0;
    font_draw_string_box(0,144,320,buf,f.edge?t->highlight:t->text_secondary,
                         bg,&font_large,FONT_ALIGN_CENTER);
    font_draw_string_box(0,172,320,msg[r],r==PROBE_FLAT?t->success:ink,
                         bg,&font_medium,FONT_ALIGN_CENTER);
}
