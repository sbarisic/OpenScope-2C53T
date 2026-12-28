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
    // 2.2 horizontal commands must reconstruct exactly the same samples
    // as the two older set-up tuples, including clipped texture starts.
    for(int row=0;row<2;row++)for(int page=0;page<4;page++)
    for(int step=-16;step<16;step++){
        packet old={0};
        unsigned flags=64|(row<<7)|page;
        int first=step<0?1504:512;
        uint16_t expected[320]={0};
        memset(&p,0,sizeof p);
        compact_bar(&s,&p,-3,60,8,flags,1536,-257,29<<8,first-step*3,step,0,0);
        material_bar(&s,&old,-3,60,8,flags,1536,-257,29<<8,first-step*3,step);
        old.check=wire_crc(&old,old.used);
        p.check=wire_crc(&p,p.used);
        assert(old.used==p.used+4 && p.data[0]==(0x7200|flags));
        assert(index_build(&p,&pal) && reference(&old,expected,tex) && reference(&p,pixels,tex));
        assert(!memcmp(expected,pixels,60*sizeof *pixels));
    }
    for(unsigned row=0;row<2;row++){
        memset(&p,0,sizeof p);
        compact_bar(&s,&p,0,32,8,row<<7,0,256,0,1024,0,1,1);
        // Later, deeper surface must still pass on stippled holes and
        // texel zero, including when a transparent column is covered.
        bar(&s,&p,0,32,3,0x4444);
        p.check=wire_crc(&p,p.used);
        assert(index_build(&p,&pal) && reference(&p,pixels,tex));
        for(unsigned x=0;x<32;x++)
            assert(pixels[x]==((x&1)==row || !(x&15)?0x4444:0xc040+(x&15)));
    }
    memset(&p,0,sizeof p);
    compact_bar(&s,&p,319,350,2,0,0,0,0,65535,15,0,0);
    compact_bar(&s,&p,0,319,2,0,0,0,0,12,-16,0,0);
    p.check=wire_crc(&p,p.used);
    assert(!s.skipped && reference(&p,pixels,tex));
    assert(pixels[319]==0xc070 && pixels[0]==0xc000 && pixels[318]==0xc000);
    // Give each quadrant a different signature. Crossing x=32 must
    // wrap within the selected mip level, even for an offset origin.
    for (unsigned y=0;y<32;y++) for (unsigned i=0;i<8;i++) {
        unsigned w=0;
        for (unsigned x=4*i;x<4*i+4;x++)
            w|=((x%16+5*(x/16)+7*(y/16))%16)<<(4*(x%4));
        tex[64+256+y*8+i]=w;
    }
    static const unsigned threshold[2][2]={{0,2},{3,1}};
    for (unsigned level=1;level<=2;level++) for (unsigned quadrant=0;quadrant<4;quadrant++)
    for (unsigned row=0;row<2;row++) for (unsigned frac=0;frac<4;frac++) {
        unsigned flags=1|(level<<2)|(quadrant<<4)|64|(row<<7);
        memset(&p,0,sizeof p);
        material_bar(&s,&p,0,64,1,flags,0,256,31<<8,512+frac*64,0);
        p.check=wire_crc(&p,p.used);
        assert(!s.skipped && p.data[0]==0x7100 && index_build(&p,&pal) && reference(&p,pixels,tex));
        for (unsigned x=0;x<64;x++) {
            unsigned ramp=2+(frac>threshold[row][x%2]);
            unsigned idx=((x%32)>>level)+5*(quadrant%2)+7*(quadrant/2);
            assert(pixels[x]==0xc000+ramp*16+idx%16);
        }
    }
    memset(&p,0,sizeof p);
    material_bar(&s,&p,0,2,1,4,0,1,0,0,0);
    material_bar(&s,&p,0,2,1,64|12,0,1,0,0,0);
    material_bar(&s,&p,0,2,1,0,0,1,0,2047,1);
    material_bar(&s,&p,0,2,1,0,0,1,0,0,-1);
    assert(s.skipped==4 && p.used==0);
    p.used=p.ready=156;
    assert(index_fits(&p));
    p.ready=160;
    assert(!index_fits(&p));
    puts("PASS GPU2.2 compact gradients, depth-preserving coverage and cutouts, mip wrapping, dithering, four page addressing, 128 palette entries, signed gradients, UV clipping and limits");
}
