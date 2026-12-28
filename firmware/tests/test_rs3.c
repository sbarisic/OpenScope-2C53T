/* Linux host only. Map simulated internal flash at the MCU addresses so
 * both vector checks and candidate/installed comparisons run unchanged. */
#include <assert.h>
#include <stdio.h>
#include <setjmp.h>
#include <string.h>
#include <sys/mman.h>
#include <zlib.h>
#include "fw_slots.h"
#include "rs3_boot.h"
#include "rs3_control.h"
#include "battery_filter.h"
#define RS3_TEST
#define FLASH_FS_OK 0
static rs3_state state;
#undef RS3_STATE
#define RS3_STATE (&state)
static uint8_t flash[2*FWL_SLOT_SPAN],saved[sizeof flash],images[8][RS_SIZE_0],*fwl_buf;
static unsigned size[8],rs_base,rs_limit,rs_marker;
static bool local_switch;
static jmp_buf reset;
static int cut,restoring,tear,installs;
static void rs_feed(void) {}
static void watchdog_init(void) {}
static void maintenance(void) {longjmp(reset,3);}
void rs_reset(unsigned r) {assert(!r);longjmp(reset,2);}
static int flash_fs_raw_read_jedec(uint8_t *m,uint8_t *t,uint8_t *c)
{*m=0xef;*t=0x40;*c=0x18;return 0;}
static unsigned fwl_slot_base(unsigned s)
{
    assert(s<2);
#ifdef RS3_ARCADE
    return ARC_SLOT(s);
#else
    return FWL_SLOT_A+s*FWL_SLOT_SPAN;
#endif
}
static uint32_t fwl_crc32_update(uint32_t c,const void *p,unsigned n)
{return ~crc32(~c,p,n);}
static int fwl_w25q_read(unsigned a,void *p,unsigned n)
{
    assert(fw_slot_contains(a,n));
    memcpy(p,flash+(a-FWL_SLOT_A),n);
    return 0;
}
static void safe(unsigned a,unsigned n)
{
    assert(fw_slot_contains(a,n));
    assert((a-FWL_SLOT_A)%FWL_SLOT_SPAN+n<=FWL_SLOT_SPAN-5*4096);
#ifdef RS3_ARCADE
    assert(a>=FWL_SLOT_B && a+n<=ARC_SLOT(2));
#endif
}
static int fwl_w25q_write(unsigned a,const uint8_t *p,unsigned n)
{
    safe(a,n);
    uint8_t *to=flash+(a-FWL_SLOT_A);
    if(tear>0 && !--tear) {memcpy(to,p,n/2);return 1;}
    for(unsigned j=0;j<n;j++) {assert((to[j]&p[j])==p[j]);to[j]=p[j];}
    return 0;
}
static int fwl_w25q_erase(unsigned a,unsigned n)
{
    safe(a,n);
    assert(!(a%4096) && n==4096);
    memset(flash+(a-FWL_SLOT_A),255,n);
    return 0;
}
static void fwl_ram_install(uint32_t src,uint32_t len)
{
    assert(RS3_ALLOWED(rs_base,rs_limit,rs_marker,src));
    assert(rs_base+len<=rs_limit && rs_marker+4<=len);
    uint8_t *to=(void*)(uintptr_t)rs_base,*data=flash+(src-FWL_SLOT_A);
    installs++;
    int phase=cut;
    if(restoring && installs==1) phase=0;
    else cut=0;
    memset(to,255,len);
    if(phase==1) longjmp(reset,1);
    memcpy(to,data,rs_marker);
    if(phase==2) longjmp(reset,1);
    memcpy(to+rs_marker+4,data+rs_marker+4,len-rs_marker-4);
    if(phase==3) longjmp(reset,1);
    memcpy(to+rs_marker,data+rs_marker,4);
    longjmp(reset,1);
}
#include "rs3_validate.h"
#ifdef RS3_ARCADE
static void send_line(const char *s) {fputs(s,stdout);fflush(stdout);}
#endif
#include "rs3_manager.inc"

static void load(const char *file,void *p,unsigned n,unsigned *actual)
{
    FILE *f=fopen(file,"rb");
    assert(f);
    unsigned count=fread(p,1,n,f);
    assert(fgetc(f)==EOF);
    if(actual) *actual=count;
    else assert(count==n);
    fclose(f);
}
static void upload(unsigned mask,unsigned tx)
{
    for(unsigned i=0;i<RS_COUNT;i++) memcpy(announced+i,images[i]+header_at(i),128);
    last_length=0;
    assert(begin(tx,mask,latest,announced));
    assert(!chunk(tx+1,0,0,images[0],512));
    for(unsigned j=0;j<RS_COUNT;j++) {
        unsigned id=order3[j];
        if(!(mask&(1u<<id))) continue;
        for(unsigned offset=0;offset<size[id];offset+=512) {
            unsigned n=size[id]-offset;
            if(n>512) n=512;
            assert(chunk(tx,id,offset,images[id]+offset,n));
            if(!offset) assert(chunk(tx,id,offset,images[id]+offset,n));
        }
    }
    assert(verify(tx));
    assert(!apply(tx+1,latest,mask));
    assert(apply(tx,latest,mask));
}
static int reboot(int fail)
{
    int result=setjmp(reset);
    if(result==3) return 3;
    if(result==2) {assert(inventory());return 2;}
    boot=RS_NORMAL;
    software=true;
    for(unsigned count=0;count<6;count++) {
        assert(inventory());
        recover_set();
        assert(candidate.phase==TRIAL_SET);
        assert(peers(&candidate,0));
        boot=RS_PASSED;
        state.answer=state.challenge;
        if(fail==1) software=false;
        if(fail==2) state.generation--;
        if(fail==3) state.answer^=1;
    }
    assert(0);
}
static void modify(unsigned i)
{
    rs_header *h=(void*)(images[i]+header_at(i));
    h->build[0]^=1;
    h->check=~fwl_crc32_update(~0u,h,120);
}
#ifdef RS3_ARCADE
#include "test_rs3_arcade.inc"
#else
int main(int argc,char **argv)
{
    assert(argc==12);
    battery_info_t prior={.mv=3660,.pct=34,.tick=UINT32_MAX-1};
    battery_info_t b={.tick=0};
    assert(battery_handoff_pct(b,prior)==34);
    b.tick=1;
    assert(!battery_handoff_pct(b,prior));
    b.mv=3720; b.pct=51;
    assert(battery_handoff_pct(b,prior)==36);
    b.low=1;
    assert(battery_handoff_pct(b,prior)==51);
    b.low=0; b.pct=4;
    assert(battery_handoff_pct(b,prior)==4);
    b.tick=28; b.pct=51;
    assert(battery_handoff_pct(b,prior)==51);
    uint32_t seq=0;
    assert(rs_frame(argv[11],0x1234,&seq)==0 && seq==0x456789ab);
    argv[11][4]^=1;
    assert(rs_frame(argv[11],0x1234,&seq)<0);
    for(unsigned m=1;m<=255;m++) {
        unsigned expected=(m&32)?15:((m&3?1:0)|(m&5?2:0)|(m&24?4:0)|(m&192?8:0));
        assert(trial_paths(m)==expected);
    }
    assert(mmap((void*)0x08000000,1<<20,PROT_READ|PROT_WRITE,
           MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0)==(void*)0x08000000);
    fwl_buf=work;
    load(argv[1],flash,FWL_SLOT_SPAN,NULL);
    load(argv[2],flash+FWL_SLOT_SPAN,FWL_SLOT_SPAN,NULL);
    for(unsigned i=0;i<8;i++) load(argv[3+i],images[i],capacities[i],size+i);
    assert(inventory() && legacy_good());
    unsigned old=legacy_slot;
    memcpy(saved,flash,sizeof flash);
    /* Interrupt first upload, then fail its first handshake. */
    for(unsigned i=0;i<8;i++) memcpy(announced+i,images[i]+header_at(i),128);
    assert(begin(11,255,0,announced));
    assert(chunk(11,0,0,images[0],512));
    receiving=false;
    assert(inventory() && candidate.phase==PREPARING && !current.generation);
    upload(255,12);
    assert(reboot(3)==3 && candidate.phase==RESTORING);
    assert(!begin(13,1,latest,announced));
    upload(255,14);
    assert(reboot(0)==2 && current.generation==3 && peers(&current,0));
    assert(!memcmp(saved+old*FWL_SLOT_SPAN,flash+old*FWL_SLOT_SPAN,FWL_SLOT_SPAN));
    memcpy(flash,saved,sizeof flash);
    for(unsigned i=0;i<8;i++) memset((void*)(uintptr_t)bases[i],255,capacities[i]);
    installs=0;
    assert(inventory());
    upload(255,1);
    assert(reboot(0)==2 && current.generation==1 && installs==8 && peers(&current,0));
    assert(!memcmp(saved+old*FWL_SLOT_SPAN,flash+old*FWL_SLOT_SPAN,FWL_SLOT_SPAN));
    for(unsigned i=0;i<8;i++) {
        modify(i);
        installs=0;
        upload(1u<<i,2+i);
        assert(reboot(0)==2 && installs==1 && current.generation==i+2);
        assert(peers(&current,0));
    }
    for(int failure=1;failure<=6;failure++) {
        unsigned gen=current.generation;
        modify(5); modify(6);
        installs=0;
        cut=failure>3?failure-3:0;
        upload(96,10+failure);
        assert(reboot(failure)==2 && current.generation==gen && peers(&current,0));
        assert(candidate.phase==REJECTED_SET);
        modify(5); modify(6);
    }
    for(unsigned s=1;s<=2;s++) assert(!memcmp(saved+s*FWL_SLOT_SPAN-20480,flash+s*FWL_SLOT_SPAN-20480,20480));
    journal backup=current;
    for(int n=1;n<=4;n++) {
        journal x=backup;
        tear=n;
        assert(!record_phase(&x,STAGED_SET));
        assert(scan_slot(x.slot,&x));
        assert(x.phase==(n<=2?GOOD_SET:STAGED_SET));
        memset(flash+x.slot*FWL_SLOT_SPAN+backup.seq*128,255,128);
        memset(flash+x.slot*FWL_SLOT_SPAN+4096+backup.seq*128,255,128);
    }
    journal full=current;
    full.seq=ENTRIES;
    assert(!record_phase(&full,GOOD_SET));
    modify(5);
    upload(32,19);
    restoring=1;installs=0;cut=2;
    assert(reboot(1)==3);
    assert(reboot(0)==3);
    assert(!RS3_ALLOWED(rs_base,rs_limit,rs_marker,FWL_SLOT_A));
    puts("RS3 migration, eight roles, trials, rollback, journal tears, interrupted restore and AWG guards passed");
    return 0;
}
#endif
