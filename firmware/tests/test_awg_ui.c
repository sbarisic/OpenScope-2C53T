/* Replay real input and compare each incremental repaint against a clean
 * render. Count LCD writes to catch blanking even when the final pixels match. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#define AW_UI_TEST
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
static uint16_t fpga_factory_zero_q8(uint8_t c) {(void)c;return 0;}
bool gen_fsk_active(void) {return false;}
#include "../src/ui/awg_ui.c"

static aw_program banks[2];
aw_program *volatile aw_active=banks,*volatile aw_draft=banks+1;
aw_status aw_live;
void aw_stop(void) { aw_live.state=AW_STOPPED; }
void aw_fire(void) {}
void aw_service(void) {}
bool aw_busy(void) { return aw_live.state!=AW_STOPPED; }
const char *aw_play(void) {aw_live.state=AW_PLAYING;return NULL;}
const char *aw_apply(void) {*aw_active=*aw_draft;return NULL;}
scope_state_t *scope_state_get(void) {static scope_state_t s;return &s;}
void scope_cal_trigger_label(uint8_t c,uint8_t r,int32_t l,uint16_t z,char *out,uint32_t n)
{ (void)c;(void)r;(void)l;(void)z;snprintf(out,n,"0 V"); }
const char *aw_store(unsigned op,unsigned index,aw_program *p,char buf[AW_NAME],unsigned *n)
{ (void)op;(void)index;(void)p;buf[0]=0;*n=0;return NULL; }
void draw_gen_sign(void) {}

static uint16_t lcd[240][320],expected[240][320];
static unsigned writes;
void lcd_set_pixel(uint16_t x,uint16_t y,uint16_t c)
{
    assert(x<320 && y>=16 && y<240);
    writes++;
    lcd[y][x]=c;
}
void lcd_blit_rect(uint16_t x,uint16_t y,uint16_t w,uint16_t h,const uint16_t *p)
{
    for (unsigned j=0;j<h;j++) for (unsigned i=0;i<w;i++) lcd_set_pixel(x+i,y+j,*p++);
}
void lcd_fill_rect(uint16_t x,uint16_t y,uint16_t w,uint16_t h,uint16_t c)
{
    for (unsigned j=0;j<h;j++) for (unsigned i=0;i<w;i++) lcd_set_pixel(x+i,y+j,c);
}

static unsigned frame_check(void)
{
    writes=0;
    draw_siggen_screen(0);
    unsigned count=writes;
    memcpy(expected,lcd,sizeof lcd);
    memset(lcd,0xad,sizeof lcd);
    aw_invalidate();
    draw_siggen_screen(0);
    for (unsigned y=16;y<240;y++) for (unsigned x=0;x<320;x++)
        if (expected[y][x]!=lcd[y][x] || lcd[y][x]==0xadad) {
            fprintf(stderr,"Mismatch %u,%u page %u row %u\n",x,y,page,row);
            assert(0);
        }
    return count;
}
static unsigned press(button_id_t b) {assert(aw_key(b));return frame_check();}
int main(void)
{
    siggen_init(NULL);
    for (unsigned t=0;t<THEME_COUNT;t++) {
        theme_set(t);
        siggen_set_waveform(SIGGEN_SINE);
        frame_check();
        assert(frame_check()==0);
        assert(lcd[18][86]==theme_get()->highlight && lcd[18][234]==theme_get()->highlight);
        siggen_set_waveform(SIGGEN_SQUARE); frame_check();
        siggen_duty_cycle_up();
        assert(frame_check()<8000);
        siggen_duty_cycle_down(); frame_check();
        for (unsigned w=1;w<SIGGEN_NOISE;w++) {siggen_set_waveform(w);frame_check();}
        press(BTN_MOVE);
        assert(press(BTN_DOWN)<20000);
        press(BTN_OK);
        press(BTN_DOWN);
        press(BTN_DOWN);
        assert(press(BTN_RIGHT)<4000);
        for (unsigned j=0;j<12;j++) press(BTN_DOWN);
        press(BTN_PRM);
        press(BTN_MOVE); press(BTN_DOWN); press(BTN_SELECT);
        press(BTN_MENU); press(BTN_PRM);
        for (unsigned j=0;j<8;j++) press(BTN_DOWN);
        press(BTN_MENU); press(BTN_SAVE);press(BTN_DOWN);press(BTN_DOWN);
        press(BTN_OK);press(BTN_UP);press(BTN_RIGHT);press(BTN_OK);
        press(BTN_MENU);press(BTN_MENU);press(BTN_MENU);
    }
    puts("PASS generator incremental frames, markers, edit budgets and themes");
}
