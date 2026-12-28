/* Compare the firmware's wire bytes directly against the pin-constrained .fs file. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static FILE *fs;
static unsigned sent,feeds;
static void watchdog_feed(void) { feeds++; }
static void bb(uint8_t x)
{
    for (unsigned i=0;i<8;i++) {
        char c;
        assert(fscanf(fs," %c",&c)==1 && c=='0'+((x>>(7-i))&1));
    }
    sent++;
}

#include "bitstream.inc"

int main(int argc,char **argv)
{
    static uint64_t workspace[8448];
    static uint8_t test[GPU_PAYLOAD_SIZE];
    assert(argc==2 && (fs=fopen(argv[1],"r")));
    assert(!bitstream(NULL,false));
    assert(!rs_unpack(workspace,gpu_packed,sizeof gpu_packed-1,GPU_PAYLOAD_SIZE));
    const uint8_t *p=prepare_image(workspace);
    assert(p && !sent && feeds==29);
    assert(bitstream(p,true) && sent==SSPI_BYTES && feeds==58);
    char extra;
    assert(fscanf(fs," %c",&extra)==EOF && !ferror(fs));
    fclose(fs);
    memcpy(test,p,sizeof test);
    uint8_t *mask=test+(sizeof test-SSPI_MAP);
    test[sizeof test-1]|=128;
    assert(!bitstream(test,false));
    memcpy(test,p,sizeof test);
    memset(mask,255,SSPI_MAP);
    mask[SSPI_MAP-1]=63;
    assert(!bitstream(test,false));
    if (mask!=test) {
        memset(mask,0,SSPI_MAP);
        assert(!bitstream(test,false));
        memcpy(test,p,sizeof test);
        test[0]=0;
        assert(!bitstream(test,false));
        test[0]=p[0]==1?2:1;
        assert(!bitstream(test,false));
    }
    assert(sent==SSPI_BYTES);
    printf("PASS %u SSPI bytes match .fs file, truncated or malformed input rejected\n",sent);
}
