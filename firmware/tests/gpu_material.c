// GPU2 semantic checks, including negative light steps and clipped starts.
#include "../src/gpu/raster.c"
#include "index_wire.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    static scene s;
    uint16_t pack[1152],tex[TEX_WORDS]={0},pixels[320]={0};
    for (unsigned i=0;i<1024;i++) {
        unsigned a=(i/256+i%4*4)&15;
        pack[i]=0;
        for (unsigned j=0;j<4;j++) pack[i]|=((a+j)&15)<<(j*4);
    }
    for (unsigned i=0;i<128;i++) pack[1024+i]=0xc000+i;
    scene_begin(&s,0);
    s.materials=pack;
    packet p;
    for (unsigned i=0;i<GPU_UPLOADS;i++) {
        texture_packet(&s,&p,i);
        assert(reference(&p,pixels,tex));
    }
    assert(!memcmp(tex+64,pack,sizeof pack));
    index_palette pal={0};
    for (int page=0;page<4;page++) for (int ramp=0;ramp<8;ramp++)
    for (int sign=-1;sign<=1;sign+=2) {
        memset(&p,0,sizeof p);
        material_bar(&s,&p,-1,32,1,page,-256*sign,256*sign,31<<8,ramp<<8,0);
        p.check=wire_crc(&p,p.used);
        assert(!s.skipped && index_build(&p,&pal) && reference(&p,pixels,tex));
        for (int x=0;x<32;x++) assert(pixels[x]==0xc000+16*ramp+((x*sign+page)&15));
    }
    for (int sign=-1;sign<=1;sign+=2) {
        memset(&p,0,sizeof p);
        material_bar(&s,&p,312,320,1,3,31<<8,0,31<<8,sign<0?1792:0,sign*256);
        p.check=wire_crc(&p,p.used);
        assert(!s.skipped && reference(&p,pixels,tex));
        for (int i=0;i<8;i++) assert(pixels[312+i]==0xc002+16*(sign<0?7-i:i));
    }
    memset(&p,0,sizeof p);
    material_bar(&s,&p,0,2,1,4,0,1,0,0,0);
    material_bar(&s,&p,0,2,1,0,0,1,0,2047,1);
    material_bar(&s,&p,0,2,1,0,0,1,0,0,-1);
    assert(s.skipped==3 && p.used==0);
    p.used=p.ready=156;
    assert(index_fits(&p));
    p.ready=160;
    assert(!index_fits(&p));
    puts("PASS GPU2 four page addressing, 128 palette entries, signed gradients, UV clipping and limits");
}
