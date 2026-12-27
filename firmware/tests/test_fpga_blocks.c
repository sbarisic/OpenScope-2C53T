#include "fpga_blocks.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc,char **argv)
{
    assert(argc==4);
    static uint8_t input[130000],page[WIRE_PAGE];
    FILE *f=fopen(argv[1],"rb");
    assert(f);
    unsigned n=fread(input,1,sizeof input,f);
    fclose(f);
    unsigned role=atoi(argv[2]);
    assert(wire_check(input,n,role,page));
    assert(!wire_check(input,n,3-role,page));
    for (unsigned i=0;i<HEADER_BYTES;i++) {
        input[i]^=1;
        assert(!wire_check(input,n,role,page));
        input[i]^=1;
    }
    assert(!wire_check(input,n-1,role,page));
    for (unsigned i=HEADER_BYTES;i<n;i+=997) {
        input[i]^=0x40;
        assert(!wire_check(input,n,role,page));
        input[i]^=0x40;
    }
    f=fopen(argv[3],"wb");
    assert(f);
    const uint8_t *p=input+HEADER_BYTES;
    for (unsigned i=0;i<WIRE_BYTES;i+=WIRE_PAGE) {
        unsigned size=p[0] | p[1]<<8;
        unsigned need=WIRE_BYTES-i<WIRE_PAGE ? WIRE_BYTES-i : WIRE_PAGE;
        assert(wire_block(p+2,size,page,need));
        assert(fwrite(page,1,need,f)==need);
        p+=2+size;
    }
    fclose(f);
}
