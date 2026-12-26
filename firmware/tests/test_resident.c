/* Exercise the exact staging, journal and boot decisions against byte stores. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "resident.h"
#include "fw_slots.h"
static uint8_t mcu[994*1024],cache[2*FWL_SLOT_SPAN],scratch[512];
static uint8_t *fwl_buf=scratch;
static uint32_t fwl_slot_base(unsigned i){assert(i<2);return i?FWL_SLOT_B:FWL_SLOT_A;}
static uint32_t fwl_crc32_update(uint32_t crc,const uint8_t *p,uint32_t n) {
    for(unsigned i=0;i<n;i++) {
        crc^=p[i];
        for(unsigned j=0;j<8;j++) crc=(crc>>1)^(0xedb88320u&(0u-(crc&1)));
    }
    return crc;
}
static const uint8_t *rs_internal(unsigned id);
#include "resident_validate.h"
static const uint8_t *rs_internal(unsigned id){return mcu+(bases[id]-RS_BASE_0);}
static int fwl_w25q_read(unsigned a,uint8_t *p,unsigned n) {
    assert(fw_slot_contains(a,n)); memcpy(p,cache+(a-FWL_SLOT_A),n);return 0;
}
static unsigned writes;
static int fwl_w25q_erase(unsigned a,unsigned n) {
    assert(fw_slot_contains(a,n) && !(a%4096) && n==4096);
    writes++;memset(cache+(a-FWL_SLOT_A),255,n);return 0;
}
static int fwl_w25q_write(unsigned a,const uint8_t *p,unsigned n) {
    assert(fw_slot_contains(a,n));
    writes++;
    for(unsigned i=0;i<n;i++) {
        uint8_t *x=cache+(a-FWL_SLOT_A+i);
        assert((*x&p[i])==p[i]);*x=p[i];
    }
    return 0;
}
static void rs_feed(void){}
#include "resident_store.h"
static journal current,candidate;
static uint32_t latest;
static bool inventory(void) {
    latest=0;current=candidate=(journal){0};
    for(unsigned i=0;i<2;i++) {
        journal x;
        if(!scan_slot(i,&x)) return false;
        if(x.generation>latest) {latest=x.generation;candidate=x;}
        if(x.phase==GOOD_SET && x.generation>current.generation) current=x;
    }
    return true;
}
#include "resident_stage.h"
static uint8_t *files[5];
static const char *names[]={"scope","instrument","streaming","radio","sdr"};
static void load(unsigned i) {
    char path[80];
    snprintf(path,sizeof path,"%s.rs2",names[i]);
    FILE *f=fopen(path,"rb");assert(f);
    uint8_t *p=files[i]=malloc(capacities[i]+1);
    unsigned n=fread(p,1,capacities[i]+1,f);fclose(f);
    assert(n<=capacities[i] && n>8192);
    memcpy(announced+i,p+header_at(i),128);
    assert(n==announced[i].size && header_ok(i,announced+i));
    for(unsigned off=0;off<128;off++) {
        rs_header damaged=announced[i];
        ((uint8_t*)&damaged)[off]^=1;
        assert(!header_ok(i,&damaged));
    }
    assert(!(bases[i]%2048) && !(capacities[i]%2048));
    if(i) assert(bases[i-1]+capacities[i-1]==bases[i]);
}
static void program_fake(unsigned slot,unsigned id) {
    assert(id<5);
    uint8_t *p=(uint8_t*)rs_internal(id);
    uint32_t digest;
    rs_header h;
    assert(cached(slot,id,&h,&digest));
    memset(p,255,(h.size+2047)&~2047u);
    memcpy(p,cache+(cache_addr(slot,id)-FWL_SLOT_A),h.size);
    p[header_at(id)+124]=255;assert(!rs_valid(id));
    p[header_at(id)+124]=RS_COMMIT&255;
    assert(rs_valid(id));
}
static void stage(unsigned role,unsigned id) {
    assert(!begin(id,role,latest+1,announced));
    assert(begin(id,role,latest,announced));
    assert(!begin(id+1,role,latest,announced));
    last_length=0;
    for(unsigned i=0;i<5;i++) if((i && role==PROVISION)||role==i) {
        uint8_t *p=files[i];
        unsigned n=announced[i].size;
        assert(!chunk(id,i,1,p,512) && !chunk(id+1,i,0,p,512));
        for(unsigned off=0;off<n;off+=512) {
            unsigned len=n-off>512?512:n-off;
            assert(chunk(id,i,off,p+off,len));
            assert(chunk(id,i,off,p+off,len));
            if(!off) {p[0]^=1;assert(!chunk(id,i,off,p,len));p[0]^=1;}
        }
    }
    unsigned prior=latest;
    assert(verify(id) && latest==prior+1 && candidate.phase==STAGED_SET);
    assert(inventory() && latest==prior+1 && candidate.phase==STAGED_SET);
    assert(!apply(id+1,latest,role) && apply(id,latest,role));
    assert(inventory() && candidate.phase==INSTALLING);
}
int main(int argc,char **argv) {
    (void)argc;(void)argv;
    memset(cache,255,sizeof cache);
    for(unsigned i=0;i<5;i++) load(i);
    assert(bases[4]+capacities[4]==0x080ff800);
    memcpy(mcu,files[0],announced[0].size);
    assert(rs_valid(0) && !rs_valid(5));
    assert(!begin(1,1,0,announced));
    stage(PROVISION,1);
    for(unsigned i=1;i<5;i++) {
        assert(decide(&candidate,false,false,false)==WRITE_NEXT);
        program_fake(candidate.slot,i);
        assert(inventory() && matches(&candidate,i));
    }
    assert(peers(&candidate,5) && decide(&candidate,true,false,true)==ACCEPT);
    assert(record_phase(&candidate,GOOD_SET) && inventory());
    /* Only a newly sealed lower application can request another provision. */
    assert(!begin(2,PROVISION,latest,announced));
    rs_header *lower=(void*)(mcu+512);
    lower->build[0]^=1;
    lower->check=~fwl_crc32_update(~0u,mcu+512,120);
    assert(rs_valid(0) && !matches(&current,0));
    assert(!begin(2,PROVISION,latest,announced));
    announced[0]=*lower;
    stage(PROVISION,2);
    assert(candidate.slot!=current.slot && cache_intact(&current));
    assert(peers(&candidate,5) && decide(&candidate,true,false,true)==ACCEPT);
    assert(record_phase(&candidate,GOOD_SET) && inventory());
    for(unsigned i=1;i<5;i++) if(update_role(i)) {
        uint8_t *p=files[i];
        unsigned off=header_at(i);
        rs_header *h=(void*)(p+off);
        p[off+328]^=1;
        h->crc=~fwl_crc32_update(fwl_crc32_update(~0u,p,off),p+off+128,h->size-off-128);
        h->check=~fwl_crc32_update(~0u,p+off,120);
        announced[i]=*h;
        stage(i,10+i);
        unsigned backup=current.slot,trial=candidate.slot;
        assert(trial!=backup && cache_intact(&current));
        assert(decide(&candidate,false,false,true)==REVERT);
        program_fake(trial,i);
        assert(decide(&candidate,true,false,false)==REVERT);
        assert(decide(&candidate,true,false,true)==TRY_ONCE);
        assert(record_phase(&candidate,TRIAL_SET) && inventory());
        assert(decide(&candidate,true,false,true)==REVERT);
        assert(decide(&candidate,true,true,false)==REVERT);
        assert(decide(&candidate,true,true,true)==ACCEPT);
        assert(record_phase(&candidate,RESTORING) && inventory());
        assert(decide(&candidate,false,false,true)==MAINTENANCE);
        program_fake(backup,i);
        assert(decide(&candidate,true,false,true)==FINISH_REVERT);
        assert(record_phase(&candidate,REJECTED_SET) && inventory() && peers(&current,5));
        assert(cache_intact(&current));
        stage(i,30+i);
        program_fake(candidate.slot,i);
        assert(record_phase(&candidate,TRIAL_SET));
        assert(record_phase(&candidate,GOOD_SET));
        uint8_t *mark=cache+candidate.slot*FWL_SLOT_SPAN+(candidate.seq-1)*64+60;
        mark[0]^=1;
        assert(inventory() && current.slot==trial);
        mark[0]^=1;
        unsigned before=writes;
        assert(inventory() && peers(&current,5) && writes==before);
        cache[cache_addr(current.slot,i)-FWL_SLOT_A+200]^=1;
        assert(!cache_intact(&current));
        cache[cache_addr(current.slot,i)-FWL_SLOT_A+200]^=1;
    }
    memcpy(files[0],mcu,announced[0].size);
    lower=(void*)(files[0]+512);
    lower->build[0]^=1;
    lower->check=~fwl_crc32_update(~0u,files[0]+512,120);
    announced[0]=*lower;
    stage(RS_SCOPE,51);
    assert(decide(&candidate,false,false,false)==MAINTENANCE);
    assert(!matches(&candidate,0) && peers(&candidate,0));
    program_fake(candidate.slot,0);
    assert(peers(&candidate,5) && decide(&candidate,true,false,true)==ACCEPT);
    assert(record_phase(&candidate,GOOD_SET) && inventory() && cache_intact(&current));
    puts("PASS resident layout, torn validity, duplicate data, migration, all FPGA roles, trial, rollback and promotion");
}
