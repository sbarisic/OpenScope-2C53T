// Both roles execute from the same internal address. A cache entry is
// installable through the picker only if it has a paired ABI and its peer
// matches the running image exactly. FWC1 CRC covers the descriptor too.
#include "app_pair.h"
__attribute__((section(".app_pair"),used))
const app_tag running_app = {PAIR_MAGIC,0x2c53,1,
#ifdef SDR_GUEST
    APP_RADIO,0x5101,
#else
    APP_INSTRUMENT,0xd201,
#endif
    __DATE__ " " __TIME__};

#ifdef FW_LOADER_HOST_TEST
extern uint8_t test_internal_flash[];
#define CURRENT_BYTES test_internal_flash
#else
#define CURRENT_BYTES ((const uint8_t *)(uintptr_t)FWL_APP_BASE)
#endif

bool app_switch(void)
{
    if(!fwl_buf || fw_loader_active()) return false;
    int target=-1,source=-1;
    for(unsigned slot=0;slot<2;slot++) {
        fwl_manifest_t m;
        uint32_t addr=fwl_slot_base(slot)+FWL_DATA_OFF,vector[2];
        app_tag tag;
        if(!fwl_read_manifest(slot,&m) ||
           fwl_w25q_read(addr,(uint8_t*)vector,sizeof vector) ||
           fwl_w25q_read(addr+PAIR_DESCRIPTOR,(uint8_t*)&tag,sizeof tag) ||
           !app_valid(&tag,vector[0],vector[1],m.size)) return false;
        bool self=tag.kind==running_app.kind;
        uint32_t crc=~0u;
        for(uint32_t off=0;off<m.size;off+=FWL_CHUNK) {
            unsigned n=m.size-off;
            if(n>FWL_CHUNK) n=FWL_CHUNK;
            if(fwl_w25q_read(addr+off,fwl_buf,n)) return false;
            if(self && memcmp(fwl_buf,CURRENT_BYTES+off,n))
                return false;
            crc=fwl_crc32_update(crc,fwl_buf,n);
        }
        if(~crc!=m.crc) return false;
        if(self) source=slot; else target=slot;
    }
    if(source<0 || target<0) return false;
    local_switch=true;
    bool ok=fw_loader_install_slot(target);
    local_switch=false;
    return ok;
}
