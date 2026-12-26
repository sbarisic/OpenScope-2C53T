#include <assert.h>
#include <stdio.h>
#include <math.h>
#include "receiver.h"
#include "app_pair.h"
#include "control.h"
#include "menu_paint.h"

int main(void)
{
    for(unsigned i=0;i<6;i++) {
        assert(radio_menu_tiles(6,i)==0x3fu);
        assert(!radio_menu_tiles(i,i));
        for(unsigned j=0;j<6;j++) if(i!=j)
            assert(radio_menu_tiles(i,j)==((1u<<i)|(1u<<j)));
    }
    unsigned v;
    assert(parse_request("sdr view clock",&v)==R_CLOCK);
    assert(parse_request("sdr trace",&v)==R_TRACE);
    assert(parse_request("sdr screen",&v)==R_SCREEN);
    assert(parse_request("sdr baseband",&v)==R_BASEBAND);
    assert(parse_request("sdr tune 162000",&v)==R_TUNE && v==162000);
    assert(parse_request("sdr span 50000",&v)==R_SPAN && v==50000);
    assert(parse_request("sdr filter 2",&v)==R_FILTER && v==2);
    assert(parse_request("sdr pick",&v)==R_PICK);
    assert(parse_request("sdr symbols",&v)==R_SYMBOLS);
    assert(parse_request("sdr history",&v)==R_HISTORY);
    assert(parse_request("sdr profile",&v)==R_PROFILE);
    const char *invalid[]={"sdr key ok","sdr view openscope","sdr flash","fwapply",
        "sdr tune 6250000","sdr tune 0","sdr tune 4294967297","sdr tune 10x",
        "sdr span 3000","sdr range 10","sdr filter 3","sdr volume -1","sdr zoom "};
    for(unsigned i=0;i<sizeof invalid/sizeof *invalid;i++)
        assert(parse_request(invalid[i],&v)==R_INVALID);
    assert(sizeof(radio_storage)<=99840);
    app_tag tag={PAIR_MAGIC,0x2c53,1,APP_RADIO,0x5101,"test"};
    assert(app_valid(&tag,0x20038000,0x08007801,8192));
    assert(!app_valid(&tag,0x20038008,0x08007801,8192));
    assert(!app_valid(&tag,0x20038000,0x08009001,8192));
    assert(!app_valid(&tag,0x20038000,0x08007800,8192));
    assert(!app_valid(&tag,0x20038000,0x08007801,757762));
    tag.board++;
    assert(!app_valid(&tag,0x20038000,0x08007801,8192));
    tag.board--; tag.kind=1;
    assert(!app_valid(&tag,0x20038000,0x08007801,8192));
    assert(!radio_gap(0x28800000,0x800000));
    assert(radio_gap(0x18000002,0x7fffff)==3);
    static peak bins[SURVEY_N];
    survey_add(bins,162000,75);
    survey_add(bins,162001,45);
    assert(survey_snap(bins,300000,RF_LIMIT)==300000);
    unsigned f=survey_snap(bins,163000,100000);
    assert(f<=162000 && f>161900);
    detector d={0};
    unsigned samples=0;
    float x=0,y=0;
    for(int n=0;n<IQ_RATE;n++) {
        int16_t v=0;
        radio_iq p={(int16_t)(10000+2000*cosf(6.2831853f*1000*n/IQ_RATE)),0};
        if(demod(&d,p,1,5,&v)) {
            x+=cosf(6.2831853f*samples/8)*v;
            y+=sinf(6.2831853f*samples/8)*v;
            samples++;
        }
    }
    assert(samples==8000 && hypotf(x,y)>8000);
    puts("PASS SDR descriptor, sequence wrap, survey peaks and AM audio");
}
