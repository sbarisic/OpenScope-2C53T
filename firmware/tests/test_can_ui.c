/* Exercise the actual monitor, font rasterization and buttons on a host. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "font.h"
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

int cl_auto_threshold(cm_config draft)
{
    return draft.source==CM_DIFF ? 23:draft.invert ? 178:204;
}

void cl_request(bool run,bool leave)
{
    cl_state=leave ? CL_OFF:run ? CL_RUN:CL_STOPPED;
}
static unsigned bar_draws;
void lcd_set_pixel(uint16_t x,uint16_t y,uint16_t color)
{
    assert(x<LCD_WIDTH && y>=SOFTKEY_BAR_Y && y<LCD_HEIGHT);
    screen[y][x]=color;
}
void lcd_fill_rect(uint16_t x,uint16_t y,uint16_t w,uint16_t h,uint16_t color)
{
    assert(x+w<=LCD_WIDTH && y>=ROWS*16 && y+h<=LCD_HEIGHT);
    if (!x && y==SOFTKEY_BAR_Y && w==LCD_WIDTH) bar_draws++;
    for (unsigned j=y;j<y+h;j++) for (unsigned i=x;i<x+w;i++) screen[j][i]=color;
}
void lcd_blit_rect(uint16_t x,uint16_t y,uint16_t w,uint16_t h,const uint16_t *p)
{
    assert(x+w<=LCD_WIDTH && y+h<=LCD_HEIGHT);
    if (y<SOFTKEY_BAR_Y) {
        assert(x==0 && w==LCD_WIDTH && h==16 && y+h<=ROWS*16);
        draws++;
    }
    for (unsigned j=0;j<h;j++) memcpy(&screen[y+j][x],p+j*w,2*w);
}
static void check_bar(const char *move,const char *select,const char *trig,const char *prm)
{
    const char *expected[]={move,select,trig,prm};
    softkey_bar_t bar=can_bar();
    assert(softkey_bar_valid(&bar) && u.bar_valid && u.bar_epoch==softkey_bar_epoch(&bar));
    for (unsigned i=0;i<SOFTKEY_N;i++) {
        const softkey_t *k=&bar.key[i];
        if (!expected[i]) { assert(!k->label); continue; }
        char value[SOFTKEY_VALUE_MAX];
        assert(k->label && k->value);
        k->value(value,sizeof value);
        assert(!strcmp(value,expected[i]));
        assert(font_string_width(k->label,&font_small)<=SOFTKEY_CELL_W-5);
        assert(font_string_width(value,&font_medium)<=SOFTKEY_CELL_W-5);
    }
    for (unsigned x=SOFTKEY_CELL_W-1;x<LCD_WIDTH-1;x+=SOFTKEY_CELL_W)
        for (unsigned y=SOFTKEY_BAR_Y;y<LCD_HEIGHT;y++)
            assert(screen[y][x]==theme_get()->grid_center);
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
bool cl_copy_bank(uint8_t *p) { memset(p,0xab,520); p[6]=p[7]=0; return cl_state==CL_RUN; }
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
        draw_bar();
        check_bar("Live IDs",NULL,"Off","Diff");
        for (unsigned style=0;style<4;style++) {
            uint16_t bg=style==1 ? t->menu_selected_bg : style==2 ? t->status_bar_bg : t->background;
            uint16_t fg=style==2 ? t->highlight : style==3 ? t->warning : t->text_primary;
            line(ROWS-1,style,UINT64_C(1)<<39,"8%39s","8");
            for (unsigned i=0;i<2;i++) {
                uint16_t palette[16], ink=i ? t->highlight : fg;
                coverage_palette(palette,bg,ink);
                assert(palette[0]==bg && palette[15]==ink);
                unsigned edges=0;
                for (unsigned y=0;y<16;y++) for (unsigned x=0;x<8;x++) {
                    unsigned pair=can_font['8'-33][4*y+x/2];
                    unsigned a=x&1 ? pair&15 : pair>>4;
                    uint16_t pixel=screen[(ROWS-1)*16+y][312*i+x];
                    assert(pixel==palette[a] && screen[(ROWS-1)*16+y][8+x]==bg);
                    if (pixel!=bg && pixel!=ink) edges++;
                }
                assert(ink==bg || edges>0);
            }
        }
    }
}

static void check_units(void)
{
    static const struct { uint32_t ticks; const char *text; } cases[]={
        {0,"-"},{3191,"0.255"},{3192,"0.255"},{12500,"1.000"},
        {125000,"10.000"},{12499993,"999.999"},{12499994,"1000.00"},
        {12500000,"1000.00"},{124999999,"10000.0"},{1250000000,"100000"},
        {UINT32_MAX,"343597"}
    };
    char buf[20];
    for (unsigned i=0;i<sizeof cases/sizeof cases[0];i++) {
        interval_ms(buf,cases[i].ticks);
        assert(!strcmp(buf,cases[i].text) && strlen(buf)<=7);
    }
    nominal_kbps(buf,3); assert(!strcmp(buf,"33.333 kbps"));
    nominal_kbps(buf,10); assert(!strcmp(buf,"1000 kbps"));
    cm_start(&arena);
    cl_ui_reset();
    cl_state=CL_STOPPED;
    arena.rx.rate=5;
    arena.rx.confirmed_fd=2;
    arena.rx.clipped=arena.untracked=1;
    cl_draw();
    assert(!memcmp(u.cache[0],"CAN STOP 83.333 kbps FD 2 Mbps CLIP FULL",COLS));
    u.draft.rate=9; u.draft.data_rate=2;
    options(&arena);
    assert(!memcmp(u.cache[5]+16,"500 kbps",8));
    assert(!memcmp(u.cache[6]+16,"2000 kbps",9));
    cl_state=CL_RUN;
    draws=bar_draws=0;
}

#ifdef CAN_IMAGE
static void check_swcan(void)
{
    cm_start(&arena);
    cl_ui_reset();
    cl_state=CL_RUN;
    arena.low=21; arena.high=25;
    key(BTN_PRM); key(BTN_LEFT);
    assert(u.draft.source==CM_SWCAN && !u.draft.invert && !u.draft.rate);
    shot("sw-setup");
    key(BTN_DOWN); assert(u.option==3);
    key(BTN_RIGHT); assert(u.draft.rate==CR_SW_NORMAL);
    key(BTN_RIGHT); assert(u.draft.rate==CR_SW_FAST);
    key(BTN_DOWN); assert(u.option==5);
    key(BTN_RIGHT); key(BTN_AUTO);
    assert(!u.draft.point && u.draft.rate==CR_SW_FAST);
    key(BTN_MOVE); key(BTN_OK); cl_draw();
    cm_resume(&arena);
    assert(arena.rx.swcan && !arena.rx.manual);
    arena.rx.rate=CR_SW_NORMAL;
    arena.rx.wakes=2;
    cr_frame m={.flags=CR_SWCAN|CR_EXT,.id=0x18da1234,.len=3,.dlc=3,.data={1,2,3}};
    cm_store(&arena,&m);
    cl_draw();
    check_bar("Live IDs","Details","Off","SWCAN");
    assert(!memcmp(u.cache[0],"SW RUN 33.333 kbps Wake 2",25));
    assert(strstr(request("status"),"wakes=2"));
    assert(strstr(request("live 0"),"GM pri=6 pid=06D0 rsv=12 src=34"));
    key(BTN_SELECT);
    const char *fields="GM Pri 6  PID 06D0  Rsv 12  Src 34";
    assert(!memcmp(u.cache[5],fields,strlen(fields)));
    shot("sw-id");
    key(BTN_SELECT); key(BTN_PRM); key(BTN_RIGHT); key(BTN_OK); cl_draw();
    assert(arena.config.source==CM_DIFF && !arena.config.rate);
    cm_resume(&arena);
    assert(!arena.rx.swcan);
    m.flags=CR_EXT;
    cm_store(&arena,&m);
    cl_draw(); key(BTN_SELECT);
    assert(u.cache[5][0]==' ' && !strstr(request("live 0"),"GM pri"));
    assert(strstr(request("history 1"),"GM pri=6"));
}
#endif

static void check_input(void)
{
    cm_start(&arena);
    cl_ui_reset();
    cl_state=CL_RUN;
    const cm_config manual={.threshold=42,.rate=9,.data_rate=2,.point=80};
    arena.config=manual;
    arena.low=40;
    arena.high=44;
    arena.rx.rate=9;
    key(BTN_PRM); key(BTN_DOWN); key(BTN_DOWN);
    assert(u.option==THRESHOLD);
    check_bar("All auto","Auto","Apply","Cancel");
    shot("manual");
    key(BTN_AUTO);
    check_bar("All auto","Manual","Apply","Cancel");
    assert(!u.draft.threshold && u.draft.rate==9 && u.draft.data_rate==2 && u.draft.point==80);
    assert(!memcmp(u.cache[4]+16,"Auto  ~23 counts",16));
    assert(!memcmp(u.cache[10],"Active CH1 - CH2  40..44",24));
    assert(!memcmp(&arena.config,&manual,sizeof manual));
    shot("automatic");
    key(BTN_SELECT); assert(u.draft.threshold==23);
    key(BTN_RIGHT); assert(u.draft.threshold==24);
    key(BTN_SELECT); assert(!u.draft.threshold);
    key(BTN_LEFT); assert(u.draft.threshold==22);
    u.draft.threshold=3; key(BTN_LEFT); assert(!u.draft.threshold);
    u.draft.threshold=252; key(BTN_RIGHT); assert(!u.draft.threshold);
    key(BTN_OK); cl_draw();
    assert(!arena.config.threshold && arena.config.rate==9 &&
           arena.config.data_rate==2 && arena.config.point==80 && cl_state==CL_RUN);
    arena.config=manual;
    key(BTN_PRM); key(BTN_UP); key(BTN_SELECT);
    assert(!u.draft.point && u.draft.data_rate==2);
    key(BTN_UP); key(BTN_AUTO);
    assert(!u.draft.data_rate && u.draft.rate==9);
    key(BTN_UP); key(BTN_AUTO);
    assert(!u.draft.rate && u.draft.threshold==42);
    key(BTN_MENU); assert(!memcmp(&arena.config,&manual,sizeof manual));
    key(BTN_PRM); key(BTN_RIGHT);
    assert(u.auto_counts==204);
    key(BTN_DOWN); key(BTN_RIGHT);
    assert(u.auto_counts==178);
    key(BTN_DOWN); key(BTN_LEFT);
    assert(u.draft.threshold==177);
    key(BTN_MOVE);
    assert(u.draft.source==CM_CH1 && u.draft.invert && !u.draft.threshold &&
           !u.draft.rate && !u.draft.data_rate && !u.draft.point);
    key(BTN_PRM); assert(!memcmp(&arena.config,&manual,sizeof manual));
    key(BTN_PRM); key(BTN_MOVE); key(BTN_TRIGGER); cl_draw();
    assert(u.page==LIST && !arena.config.threshold && !arena.config.rate);
}

int main(void)
{
    cm_session *s=&arena;
    theme_init(THEME_DARK_BLUE);
#ifdef CAN_IMAGE
    check_swcan();
#endif
    check_input();
    check_units();
    cm_start(s);
    s->low=21; s->high=25;
    cl_ui_reset();
    cl_draw();
    assert(draws==ROWS && bar_draws==1 && !u.selected);
    check_bar("Live IDs",NULL,"Off","Diff");
    cl_draw();
    assert(draws==ROWS && bar_draws==1);
    cl_ui_invalidate(); cl_draw();
    assert(draws==2*ROWS && bar_draws==2);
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
    assert(!memcmp(u.cache[0],"CAN RUN 500 kbps FD 2 Mbps",26));
    assert(!memcmp(u.cache[2]+9,"dt (ms)",7));
    assert(!memcmp(u.cache[3]+9," 10.000 F ",10));
    assert(!memcmp(u.cache[4]+9,"      -",7));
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
    assert(!memcmp(u.cache[2]+9,"Time ms",7));
    assert(!memcmp(u.cache[3]+9,"     17",7));
    key(BTN_MOVE);
    cl_state=CL_STOPPED;
    assert(strstr(request("bank"),"no bank"));
    assert(strstr(request("history 0"),"id=293"));
    cl_state=CL_OFF;
    assert(strstr(request("exit"),"unavailable") && !cl_queue_key(BTN_OK));
    assert(strstr(request("live 0"),"unavailable"));
    cl_state=CL_RUN;
    check_bar("Live IDs","Details","Off","Diff");
    unsigned before=bar_draws;
    key(BTN_DOWN); key(BTN_UP);
    assert(bar_draws==before);
    shot("ids");
    key(BTN_SELECT);
    assert(u.page==DETAIL);
    check_bar("Live IDs","< Back","Off","Hex");
    assert(!memcmp(u.cache[12]+29,"AUTO stats",10));
    shot("hex");
    key(BTN_PRM);
    assert(u.fmt==1);
    check_bar("Live IDs","< Back","Off","Decimal");
    shot("dec");
    key(BTN_PRM);
    for(int j=0;j<11;j++) key(BTN_DOWN);
    for(int j=0;j<3;j++) key(BTN_RIGHT);
    m.ticks=250000;
    m.data[47]^=4;
    cm_store(s,&m);
    cl_draw();
    assert(u.offset==47 && u.fmt==2 && u.marks[6]);
    check_bar("Live IDs","< Back","Off","Binary");
    shot("bin");
    key(BTN_OK);
    assert(cl_state==CL_STOPPED);
    key(BTN_MOVE);
    assert(u.hist && u.page==LIST && u.count==23);
    check_bar("History","Details","Off","Diff");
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
    check_bar("11-bit",NULL,NULL,"< Back");
    shot("edit");
    key(BTN_OK);
    assert(s->filter[0].n==1);
    key(BTN_RIGHT); key(BTN_OK); key(BTN_OK);
    assert(s->filter[1].n==1);
    check_bar("Capture",NULL,NULL,"< Back");
    shot("filters");
    key(BTN_MENU);
    assert(u.count==16 && s->retained==23);
    key(BTN_TRIGGER); key(BTN_MOVE);
    check_bar("Display",NULL,NULL,"< Back");
    key(BTN_OK); key(BTN_MOVE);
    check_bar("29-bit",NULL,NULL,"< Back");
    key(BTN_PRM); assert(u.page==FILTERS);
    key(BTN_PRM); assert(u.page==LIST);
    key(BTN_PRM); key(BTN_RIGHT); key(BTN_PRM);
    assert(u.page==LIST && !s->config.source);
    key(BTN_PRM); key(BTN_RIGHT);
    check_bar("All auto",NULL,"Apply","Cancel");
    shot("setup");
    key(BTN_OK);
    cl_draw();
    assert(s->config.source==1 && cl_state==CL_RUN);
    key(BTN_AUTO);
    assert(u.page==STATS);
    check_bar("Live IDs","Details","Both","CH1");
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
