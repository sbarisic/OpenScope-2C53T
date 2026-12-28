#include "upload.h"
#include <assert.h>
#include <stdio.h>

static uint8_t input[UPDATE_LIMIT],received[UPDATE_LIMIT];
static upload rx;
static char apply[32];

static void reject(const char *s)
{
    assert(transfer(&rx,received,s)==FW_REJECT);
    assert(rx.staged==0 && rx.received==0 && rx.expected_crc==0);
}
static void stage(unsigned n)
{
    char s[64];
    unsigned crc=image_crc(input,n);
    snprintf(s,sizeof s,"begin %u %08x",n,crc);
    snprintf(apply,sizeof apply,"apply GPU1 %08x",crc);
    assert(transfer(&rx,received,s)==FW_READY);
    for (unsigned off=0;off<n;off+=24) {
        unsigned len=n-off<24?n-off:24;
        snprintf(s,sizeof s,"+%05x ",off);
        for (unsigned i=0;i<len;i++) snprintf(s+7+i*2,3,"%02x",input[off+i]);
        assert(transfer(&rx,received,s)==FW_NEXT);
        assert(rx.received==off+len);
    }
    assert(!memcmp(received,input,n));
}

int main(void)
{
    assert(image_crc((const uint8_t*)"123456789",9)==0xcbf43926);
    uint32_t vectors[]={0x20037fe0,APP_BASE+405};
    for (unsigned i=0;i<sizeof input;i++) input[i]=(i*103)^0x5a;
    memcpy(input,vectors,8);
    memcpy(input+388,tag,sizeof tag);
    stage(UPDATE_LIMIT);
    assert(transfer(&rx,received,apply)==FW_INSTALL);
    assert(transfer(&rx,received,"cancel")==FW_CANCEL);
    reject(apply);
    reject("begin 511 00000000");
    reject("begin 513 00000000");
    reject("begin 122884 00000000");
    reject("begin 4294967808 00000000");
    reject("begin 512 -0000001");
    reject("begin 512 00000000x");
    const char *bad[]={"+00001 aa","+0000+ aa","+00000 ff ","+00000 0g",
        "+00000 0","+00000 ","+00000 01234567890123456789012345678901234567890123456789",
        "apply GPU1 00000000"};
    for (unsigned i=0;i<sizeof bad/sizeof *bad;i++) {
        assert(transfer(&rx,received,"begin 512 00000000")==FW_READY);
        reject(bad[i]);
    }
    stage(512); reject("+00200 00");
    stage(512); received[15]^=1; reject(apply);
    stage(512); apply[6]='X'; reject(apply);
    unsigned offsets[]={0,4,6,388,403};
    for (unsigned i=0;i<sizeof offsets/sizeof *offsets;i++) {
        input[offsets[i]]^=1;
        stage(512); reject(apply);
        input[offsets[i]]^=1;
    }
    stage(512); assert(transfer(&rx,received,apply)==FW_INSTALL);
    puts("PASS SRAM upload, cancellation, offsets, length, CRC, vectors and target");
}
