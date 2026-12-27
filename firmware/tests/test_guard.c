#include <assert.h>
#include <stdio.h>
#include "../src/drivers/fw_loader.c"

uint8_t fw_loader_test_w25q[0x200000], fw_test_app[8192];
int main(void)
{
    uint8_t scratch[512],candidate[8192];
    uint32_t v[]={0x20037fe0,0x08007201};
    fw_loader_attach_scratch(scratch,sizeof scratch);
    memcpy(fw_test_app,v,8);
    memcpy(fw_test_app+0x184,guest_id,sizeof guest_id);
    memcpy(candidate,fw_test_app,sizeof candidate);
    candidate[700]++;
    uint32_t crc=~fwl_crc32_update(~0u,candidate,sizeof candidate);
    assert(!fw_loader_begin(8192,crc,0)); /* no backup */
    fwl_manifest_t m={FWL_MANIFEST_MAGIC,8192,fw_running_crc(),0};
    memcpy(fw_loader_test_w25q,&m,sizeof m);
    assert(!fw_backup_mask()); /* spoofed manifest */
    memcpy(fw_loader_test_w25q+4096,fw_test_app,8192);
    assert(fw_backup_mask()==1 && !fw_loader_begin(8192,crc,0));
    assert(fw_loader_begin(8192,crc,1));
    candidate[0x184]=0;
    fw_loader_feed(candidate,8192);
    assert(fw_loader_error()==FW_LOADER_ERR_VECTOR);
    for (unsigned i=0x100000;i<0x200000;++i) assert(!fw_loader_test_w25q[i]);
    candidate[0x184]=guest_id[0];
    assert(fw_loader_begin(8192,crc,1));
    fw_loader_feed(candidate,8192);
    assert(fw_loader_busy() && !fw_loader_begin(8192,crc,1));
    assert(fw_loader_apply());
    fw_loader_test_w25q[4096+512]++;
    assert(!fw_loader_apply());
    puts("guest recovery and pre-erase checks passed");
}
