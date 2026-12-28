// Compare incremental updates to a fresh rendering of every menu state.
// Host display uses the same fixed-width font and blending as lcd.c.
#include "bench.h"
#include "battery.h"
#include "font.h"
#include "../src/fonts/font_blend.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool launcher_visible,show,low_power;
static unsigned focus,fault,game_rate,pixels,wx,wy,ww,remaining;
static char reply[384];
struct result run;
static battery_info_t pack;
battery_info_t battery_info(void) {return pack;}
uint8_t battery_is_critical(void) {return low_power;}
static uint16_t panel[HEIGHT][WIDTH],prior[HEIGHT][WIDTH];

static void lcd_fill_rect(unsigned x,unsigned y,unsigned w,unsigned h,unsigned value)
{
    assert(w && h && x+w<=WIDTH && y+h<=HEIGHT && !remaining);
    for (unsigned j=y;j<y+h;j++) for (unsigned i=x;i<x+w;i++) panel[j][i]=value;
    pixels+=w*h;
}
static void lcd_clear(unsigned color) {lcd_fill_rect(0,0,WIDTH,HEIGHT,color);}
static void lcd_set_window(unsigned x,unsigned y,unsigned w,unsigned h)
{
    assert(!remaining && x+w<=WIDTH && y+h<=HEIGHT);
    wx=x;wy=y;ww=w;remaining=w*h;
}
static void lcd_write_pixels(const uint16_t *src,unsigned n)
{
    assert(n==ww && n<=remaining);
    memcpy(panel[wy++]+wx,src,n*2);
    pixels+=n;
    remaining-=n;
}
static void lcd_draw_string(unsigned x,unsigned y,const char *s,unsigned fg,unsigned bg)
{
    unsigned width=strlen(s)*8;
    assert(x+width<=WIDTH && y+16<=HEIGHT && !remaining);
    pixels+=width*16;
    for (;*s;s++,x+=8) {
        uint8_t bytes[64]={0};
        assert(*s>=' ' && *s<='~');
        if (*s!=' ') unpack_glyph(bytes,*s-33);
        for (int i=0;i<128;i++) {
            unsigned a=i%2?bytes[i/2]&15:bytes[i/2]>>4;
            panel[y+i/8][x+i%8]=font_blend(bg,fg,a);
        }
    }
}

#include "launcher.inc"
int main(int argc,char **argv)
{
    unsigned count=0,max=0;
    for (unsigned i=0;i<2000;i++) {
        game_rate=(unsigned[]){30,48,60}[(i/7)%3];
        focus=(i/3)&1;
        pack.mv=i%43?3810:0;
        pack.pct=(i/2)%118;
        pack.state=i%13<3?BAT_CHARGING:BAT_IDLE;
        low_power=i%29==0;
        run.error=i%37==0?25:0;
        fault=i%41==0?1:0;
        pixels=0;
        launcher();
        if (i && pixels>max) max=pixels;
        assert(!remaining);
        memcpy(prior,panel,sizeof prior);
        launcher_visible=false;
        launcher();
        assert(!memcmp(prior,panel,sizeof prior));
        pixels=0;
        launcher();
        assert(!pixels);
        count++;
    }
    assert(max<WIDTH*HEIGHT*2/5);
    if (argc>1) {
        focus=(unsigned)atoi(argv[1])&1;
        game_rate=60;
        pack.pct=82;
        launcher();
        return fwrite(panel,sizeof panel,1,stdout)!=1;
    }
    printf("PASS %u launcher transitions, identical output, worst change %u pixels, no idle writes\n",count,max);
}
