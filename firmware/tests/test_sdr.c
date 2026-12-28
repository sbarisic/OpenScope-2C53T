#include <assert.h>
#include <stdio.h>
#include <math.h>
#include "receiver.h"
#include "app_pair.h"
#include "control.h"
#include "menu_paint.h"

static unsigned encode(unsigned msg,unsigned offset)
{
    unsigned v=msg<<10;
    for(int i=25;i>=10;i--) if(v&(1u<<i)) v^=0x5b9u<<(i-10);
    return (msg<<10)|(v^offset);
}

static void test_fm(void)
{
    fm_state f;
    fm_init(&f);
    unsigned bits[16*104],count=0,sign=0;
    const char name[]="TEST 123";
    for(unsigned n=0;n<16;n++) {
        unsigned k=n%4;
        unsigned data[]={encode(0xb123,0xfc),encode(k,0x198),
            encode(0,0x168),encode(name[k*2]*256+name[k*2+1],0x1b4)};
        for(int j=0;j<4;j++) for(int b=25;b>=0;b--) {
            sign^=(data[j]>>b)&1;
            bits[count++]=sign;
        }
    }
    double phase=0,x=0,y=0;
    unsigned samples=0;
    for(unsigned i=0;i<FM_RATE;i++) {
        double t=i/(double)FM_RATE,a=6.28318530718*t;
        double bit=1187.5*t+.31;
        double symbol=(bits[(unsigned)bit]?1:-1)*sin(6.28318530718*bit);
        phase+=6.28318530718*(650+24000*sin(a*1000)+6750*sin(a*19000)+
                     2600*symbol*sin(a*57000+.3))/FM_RATE;
        radio_iq z={(int16_t)(1000*cos(phase)),(int16_t)(1000*sin(phase))};
        int16_t v;
        if(fm_sample(&f,z,5,&v)) {
            x+=cos(6.28318530718*samples/50)*v;
            y+=sin(6.28318530718*samples/50)*v;
            samples++;
        }
    }
    assert(samples==FM_AUDIO && hypot(x,y)>50000000);
    assert(f.quality==8 && f.mr>150 && f.mr<190);
    assert(f.pi==0xb123 && f.confirmed==15 && !strcmp(f.ps,name));
    fm_reset(&f);
    assert(!f.quality && !f.pi && !f.confirmed);
    for(unsigned n=0;n<FM_RATE/2;n++) {
        int16_t v;
        if(fm_sample(&f,(radio_iq){0,0},10,&v)) assert(v==0);
    }
    assert(!f.quality && !f.pi);
    puts("PASS FM alias, pilot, mono PCM, RDS PI and PS, retune, silence");
}

int main(void)
{
    for(unsigned n=2;n<=11;n++) for(unsigned i=0;i<n;i++) {
        assert(radio_menu_tiles(n,i,n)==(1u<<n)-1);
        assert(!radio_menu_tiles(i,i,n));
        for(unsigned j=0;j<n;j++) if(i!=j)
            assert(radio_menu_tiles(i,j,n)==((1u<<i)|(1u<<j)));
    }
    test_fm();
    unsigned v;
    assert(parse_request("sdr audio",&v)==R_AUDIO);
    assert(parse_request("sdr view fm",&v)==R_FM);
    assert(parse_request("sdr dial 105400",&v)==R_DIAL && v==105400);
    assert(parse_request("sdr dial 87499",&v)==R_INVALID);
    assert(parse_request("sdr dial 108001",&v)==R_INVALID);
    assert(parse_request("sdr seek",&v)==R_SEEK);
    assert(fm_alias(105400)==5400000 && fm_alias(99200)==800000);
    assert(fm_alias(106600)==5900000 && fm_alias(100000)==0);
    assert(fm_alias(93900)==6100000 && fm_alias(93750)==6250000);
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
