/* Exercise both actual cached images without invoking RAM programming. */
#include <stdio.h>
#include <assert.h>
#include "fw_loader.c"
uint8_t fw_loader_test_w25q[2*FWL_SLOT_SPAN];
uint8_t test_internal_flash[FWL_DATA_MAX];
static uint8_t scratch[FWL_CHUNK];
static void stage(unsigned slot,const char *file, int own)
{
    FILE *f=fopen(file,"rb");
    assert(f);
    unsigned char *p=fw_loader_test_w25q+slot*FWL_SLOT_SPAN;
    unsigned n=fread(p+FWL_DATA_OFF,1,FWL_DATA_MAX,f);
    assert(n>=FWL_MIN_IMAGE && fgetc(f)==EOF);
    fclose(f);
    fwl_manifest_t h={FWL_MANIFEST_MAGIC,n,~fwl_crc32_update(~0u,p+FWL_DATA_OFF,n),0};
    memcpy(p,&h,sizeof h);
    if(own) memcpy(test_internal_flash,p+FWL_DATA_OFF,n);
}
int main(int argc,char **argv)
{
    assert(argc==3);
    fw_loader_attach_scratch(scratch,sizeof scratch);
    unsigned self=running_app.kind-1,target=1-self;
    stage(self,argv[1+self],1);
    assert(!app_switch());
    stage(target,argv[1+target],0);
    assert(!fw_loader_install_slot(target));
    assert(app_switch());
    test_internal_flash[1024]^=1;
    assert(!app_switch());
    test_internal_flash[1024]^=1;
    for(unsigned i=0;i<2;i++) {
        unsigned p=i*FWL_SLOT_SPAN+FWL_DATA_OFF;
        fw_loader_test_w25q[p+2023]^=1;
        assert(!app_switch());
        fw_loader_test_w25q[p+2023]^=1;
        fw_loader_test_w25q[p+PAIR_DESCRIPTOR]^=1;
        assert(!app_switch());
        fw_loader_test_w25q[p+PAIR_DESCRIPTOR]^=1;
    }
    assert(app_switch());
    stage(target,argv[1+self],0);
    assert(!app_switch());
    puts("PASS paired application validation");
}
