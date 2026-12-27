/* Exercise the actual monitor, font rasterization and buttons on a host. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#define CAN_UI_TEST
#define FONT_MONO_DEFINE
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
#define __DMB() ((void)0)
#include "../src/ui/can_ui.c"

static cm_session arena;
cm_session *cl_session=&arena;
volatile uint8_t cl_state=CL_RUN,cl_error;
static unsigned draws;
static uint16_t screen[240][320];

void cl_request(bool run,bool leave)
{
    cl_state=leave ? CL_OFF:run ? CL_RUN:CL_STOPPED;
}
void lcd_blit_rect(uint16_t x,uint16_t y,uint16_t w,uint16_t h,const uint16_t *p)
{
    assert(x==0 && w==320 && h==16 && y+h<=240);
    memcpy(screen[y],p,2*w*h);
    draws++;
}
static void key(unsigned k) { cl_key(k); cl_draw(); }

static char reply[1500];
static uint8_t shell_bus_scratch[2048];
static void usb_send_str(const char *text)
{
    assert(strlen(reply)+strlen(text)<sizeof reply);
    strcat(reply,text);
}
static void usb_debug_printf(const char *fmt,...) __attribute__((format(printf,1,2)));
static void usb_debug_printf(const char *fmt,...)
{
    char line[256];
    va_list ap;
    va_start(ap,fmt);
    int n=vsnprintf(line,sizeof line,fmt,ap);
    va_end(ap);
    assert(n>=0 && n<(int)sizeof line);
    usb_send_str(line);
}
bool cl_copy_bank(uint8_t *p) { memset(p,0xab,520); return cl_state==CL_RUN; }
#include "can_console.h"
static const char *request(const char *args)
{
    reply[0]=0;
    cmd_can(args);
    return reply;
}

static void shot(const char *name)
{
    const char *path=getenv("CAN_SHOTS");
    if (!path) return;
    char file[512];
    snprintf(file,sizeof file,"%s/%s.ppm",path,name);
    FILE *f=fopen(file,"wb");
    assert(f);
    fprintf(f,"P6\n320 240\n255\n");
    for(unsigned y=0;y<240;y++) for(unsigned x=0;x<320;x++) {
        unsigned p=screen[y][x];
        fputc((p>>11)*255/31,f);
        fputc(((p>>5)&63)*255/63,f);
        fputc((p&31)*255/31,f);
    }
    fclose(f);
}

static void check_antialiasing(void)
{
    /* Exercise normal and highlighted edges over all four backgrounds,
     * including the last cell in the strip and the white theme. */
    for (unsigned id=0;id<THEME_COUNT;id++) {
        theme_init(id);
        const theme_t *t=theme_get();
        cl_ui_invalidate();
        for (unsigned style=0;style<4;style++) {
            uint16_t bg=style==1 ? t->menu_selected_bg : style==2 ? t->status_bar_bg : t->background;
            uint16_t fg=style==2 ? t->ch2 : style==3 ? t->warning : t->text_primary;
            line(14,style,UINT64_C(1)<<39,"8%39s","8");
            for (unsigned i=0;i<2;i++) {
                uint16_t palette[16], ink=i ? t->highlight : fg;
                coverage_palette(palette,bg,ink);
                assert(palette[0]==bg && palette[15]==ink);
                unsigned edges=0;
                for (unsigned y=0;y<16;y++) for (unsigned x=0;x<8;x++) {
                    unsigned pair=can_font['8'-33][4*y+x/2];
                    unsigned a=x&1 ? pair&15 : pair>>4;
                    uint16_t pixel=screen[224+y][312*i+x];
                    assert(pixel==palette[a] && screen[224+y][8+x]==bg);
                    if (pixel!=bg && pixel!=ink) edges++;
                }
                assert(ink==bg || edges>0);
            }
        }
    }
}

int main(void)
{
    cm_session *s=&arena;
    theme_init(THEME_DARK_BLUE);
    cm_start(s);
    s->low=21; s->high=25;
    cl_ui_reset();
    cl_draw();
    assert(draws==15 && !u.selected);
    cl_draw();
    assert(draws==15);
    cl_ui_invalidate(); cl_draw();
    assert(draws==30);
    cr_frame m={.id=0x18da1234,.flags=CR_FD|CR_EXT|CR_BRS|CR_ACK,.len=64,.dlc=15};
    for(unsigned i=0;i<64;i++) m.data[i]=i*39;
    m.data[47]=0x7b;
    s->rx.rate=9; s->rx.confirmed_fd=2;
    cm_store(s,&m);
    m.ticks=125000;
    m.data[47]^=4;
    cm_store(s,&m);
    for(unsigned j=0;j<20;j++) {
        cr_frame classic={.id=0x280+j,.len=8,.dlc=8,.flags=CR_ACK,.ticks=140000+j*4200};
        memcpy(classic.data,m.data+j,8);
        cm_store(s,&classic);
    }
    cl_draw();
    assert(u.count==21 && u.chosen.id==m.id);
    assert(strstr(request("status"),"rate=500000") && strstr(reply,"rows=21"));
    assert(strstr(request("live 0"),"id=18DA1234") && strstr(reply,"count=2") &&
           strlen(strstr(reply,"data="))==5+128+2);
    assert(strstr(request("history 0"),"id=293"));
    assert(strstr(request("live 21"),"empty"));
    assert(strstr(request("history 512"),"can status"));
    assert(strstr(request("live 0x1"),"can status"));
    assert(strstr(request("live 99999999999"),"can status"));
    assert(strlen(request("bank"))==9+1040+2);
    assert(!strcmp(request("headers"),"CAN headers \r\n"));
    cl_display_hold=true;
    assert(cl_queue_key(BTN_MOVE));
    cl_draw();
    assert(!u.hist);
    cl_display_hold=false;
    cl_draw();
    assert(u.hist);
    key(BTN_MOVE);
    cl_state=CL_STOPPED;
    assert(strstr(request("bank"),"no bank"));
    assert(strstr(request("history 0"),"id=293"));
    cl_state=CL_OFF;
    assert(strstr(request("exit"),"unavailable") && !cl_queue_key(BTN_OK));
    assert(strstr(request("live 0"),"unavailable"));
    cl_state=CL_RUN;
    shot("ids");
    key(BTN_SELECT);
    assert(u.page==DETAIL);
    shot("hex");
    key(BTN_PRM);
    assert(u.fmt==1);
    shot("dec");
    key(BTN_PRM);
    for(int j=0;j<11;j++) key(BTN_DOWN);
    for(int j=0;j<3;j++) key(BTN_RIGHT);
    m.ticks=250000;
    m.data[47]^=4;
    cm_store(s,&m);
    cl_draw();
    assert(u.offset==47 && u.fmt==2 && u.marks[6]);
    shot("bin");
    key(BTN_OK);
    assert(cl_state==CL_STOPPED);
    key(BTN_MOVE);
    assert(u.hist && u.page==LIST && u.count==23);
    shot("history");
    key(BTN_SELECT);
    assert(u.prior[47]==4);
    key(BTN_SELECT);
    key(BTN_MOVE);
    key(BTN_DOWN);
    key(BTN_TRIGGER);
    key(BTN_OK);
    assert(!strcmp(u.pattern,"280"));
    key(BTN_RIGHT); key(BTN_RIGHT); key(BTN_DOWN);
    assert(!strcmp(u.pattern,"28X"));
    shot("edit");
    key(BTN_OK);
    assert(s->filter[0].n==1);
    key(BTN_RIGHT); key(BTN_OK); key(BTN_OK);
    assert(s->filter[1].n==1);
    shot("filters");
    key(BTN_MENU);
    assert(u.count==16 && s->retained==23);
    key(BTN_PRM); key(BTN_RIGHT);
    shot("setup");
    key(BTN_OK);
    cl_draw();
    assert(s->config.source==1 && cl_state==CL_RUN);
    key(BTN_AUTO);
    assert(u.page==STATS);
    shot("stats");
    key(BTN_RIGHT); assert(u.perf);
    shot("timing");
    key(BTN_LEFT); assert(!u.perf);
    assert(strstr(request("reset"),"resetting"));
    cl_draw();
    assert(cl_state==CL_STOPPED && !cl_display_busy);
    cl_draw();
    assert(cl_state==CL_RUN && !cl_display_busy && !s->retained && !s->config.source);
    assert(u.page==LIST);
    key(BTN_MENU);
    assert(cl_state==CL_OFF);
    check_antialiasing();
    puts("CAN UI: views, pause, formats, filters, controls, 320x240 bounds and antialiasing in all themes OK");
}
