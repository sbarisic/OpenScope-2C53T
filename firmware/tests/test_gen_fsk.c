/* Host reference for GEN, including phase continuity across repeats. */
#include "gen_fsk.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    gen_fsk_t p;
    const char *bad[] = {"","0 1 1 0","24501 1 1 0","6000 3 1 0",
        "6000 5 0 0","6000 5 256 0","6000 1 1 ","6000 5 1 01x",
        "6000 1 25 0","6000 1 1 1 1","99999999999 1 1 0",
        "6000 1000 1 00000000000000000000000000000000000000000000000000000000000000000"};
    for (unsigned i=0; i<sizeof bad / sizeof *bad; i++)
        assert(!gen_fsk_plan(&p,bad[i]));
    uint16_t lut[256], block[128];
    for (unsigned i=0; i<256; i++) lut[i]=i+1;
    for (unsigned rate=1; rate<=1000; rate++) {
        if (1000%rate) continue;
        char cmd[64];
        snprintf(cmd,sizeof cmd,"24217 %u 3 10011001",rate);
        assert(gen_fsk_plan(&p,cmd));
        unsigned len=128000/rate;
        assert(p.total==24*len);
        for (unsigned t=0; t<24*len; t++) {
            if (!(t%128)) gen_fsk_fill(&p,block,lut);
            unsigned freq="10011001"[(t/len)%8]=='1'?24717:23717;
            unsigned phi=(96000ULL+23717ULL*(t/len)*len+(t%len)*freq)%128000;
            assert(block[t%128]==lut[phi/500]);
        }
        gen_fsk_fill(&p,block,lut);
        for (unsigned i=0; i<128; i++) assert(!block[i]);
    }
    puts("GEN FSK PASS");
}
