#pragma once
/* Two journal sectors per cache. The older committed set is not edited.
 * Each state change consumes a new, independently committed record. */
enum { EMPTY_SET, STAGED_SET, INSTALLING, TRIAL_SET, RESTORING, REJECTED_SET, GOOD_SET };
enum { PROVISION=5, ENTRIES=16, PAYLOAD=8192 };
typedef struct {
    uint32_t magic,generation,slot,role,phase,seq,tx,reason;
    uint32_t digest[5],attempt,crc,commit;
} journal;
_Static_assert(sizeof(journal)==64,"journal");
static bool update_role(unsigned i) {return i<=RS_SDR;}
static uint32_t cache_addr(unsigned slot,unsigned id)
{
    return fwl_slot_base(slot)+PAYLOAD+bases[id]-RS_BASE_0;
}
static bool entry_valid(const journal *e,unsigned slot)
{
    return e->magic==RS_MAGIC && e->commit==RS_COMMIT && e->generation &&
        e->slot==slot && e->seq && e->seq<=ENTRIES && e->tx &&
        (update_role(e->role)||e->role==PROVISION) &&
        e->phase>=STAGED_SET && e->phase<=GOOD_SET &&
        e->crc==~fwl_crc32_update(~0u,(const void*)e,56);
}
static bool scan_slot(unsigned slot,journal *out)
{
    *out=(journal){0};
    for(unsigned copy=0;copy<2;copy++) {
        for(unsigned j=0;j<ENTRIES;j++) {
            journal x;
            if(fwl_w25q_read(fwl_slot_base(slot)+copy*4096+j*64,(void*)&x,64)) return false;
            if(!entry_valid(&x,slot) || x.seq!=j+1) continue;
            if(x.seq==out->seq && memcmp(&x,out,64)) return false;
            if(x.seq>out->seq) *out=x;
        }
    }
    return true;
}
static bool record_phase(journal *e,unsigned phase)
{
    /* Skip torn pages instead of ever trying to set a NOR bit back to 1. */
    for(;e->seq<ENTRIES;++e->seq) {
        uint8_t bytes[64]; bool empty=true;
        for(unsigned c=0;c<2;c++) {
            if(fwl_w25q_read(fwl_slot_base(e->slot)+4096*c+64*e->seq,bytes,64)) return false;
            for(unsigned k=0;k<64;k++) if(bytes[k]!=255) empty=false;
        }
        if(empty) break;
    }
    if(e->seq>=ENTRIES) return false;
    e->phase=phase;
    e->seq++;
    e->crc=~fwl_crc32_update(~0u,(const void*)e,56);
    e->commit=RS_COMMIT;
    if(!entry_valid(e,e->slot)) return false;
    for(unsigned copy=0;copy<2;copy++) {
        journal verify;
        uint32_t p=fwl_slot_base(e->slot)+copy*4096+(e->seq-1)*64;
        if(fwl_w25q_write(p,(const void*)e,60) ||
           fwl_w25q_write(p+60,(const uint8_t*)e+60,4) ||
           fwl_w25q_read(p,(void*)&verify,64) || memcmp(e,&verify,64)) return false;
    }
    return true;
}
static bool cached(unsigned slot,unsigned id,rs_header *h,uint32_t *digest)
{
    if(slot>1 || id>=5) return false;
    unsigned src=cache_addr(slot,id),skip=header_at(id);
    if(fwl_w25q_read(src+skip,(void*)h,sizeof *h) || !header_ok(id,h)) return false;
    uint32_t whole=~0u,payload=~0u;
    for(unsigned j=0;j<h->size;j+=512) {
        unsigned n=h->size-j;
        if(n>512) n=512;
        if(fwl_w25q_read(src+j,fwl_buf,n)) return false;
        if(!j && skip && !vector_ok((const void*)fwl_buf,h)) return false;
        whole=fwl_crc32_update(whole,fwl_buf,n);
        unsigned omit=j==skip?128:0;
        payload=fwl_crc32_update(payload,fwl_buf+omit,n-omit);
        rs_feed();
    }
    *digest=~whole;
    return h->crc==~payload;
}
static bool cache_intact(const journal *e)
{
    if(!entry_valid(e,e->slot)) return false;
    for(unsigned i=0;i<5;i++) {
        uint32_t crc;
        rs_header h;
        if(!cached(e->slot,i,&h,&crc)||crc!=e->digest[i]) return false;
    }
    return true;
}
static bool matches(const journal *e,unsigned id)
{
    if(!rs_valid(id)) return false;
    const uint8_t *p=rs_internal(id);
    const rs_header *h=(const void*)(p+header_at(id));
    /* CRC over a header followed by its own CRC has a fixed residue.
     * Compare the sealed descriptor too, including a build-only change. */
    rs_header stored;
    return !fwl_w25q_read(cache_addr(e->slot,id)+header_at(id),(void*)&stored,sizeof stored)
        && !memcmp(&stored,h,sizeof stored)
        && ~fwl_crc32_update(~0u,p,h->size)==e->digest[id];
}
static bool peers(const journal *e,unsigned except)
{
    for(unsigned i=0;i<5;i++) {
        rs_feed();
        if(i!=except && !matches(e,i)) return false;
    }
    return true;
}
/* Decisions are shared with the power-cut simulation. A failed restore
 * may never recurse. Initial migration has no previous resident set. */
enum decision { NORMAL_BOOT, MAINTENANCE, WRITE_NEXT, TRY_ONCE, ACCEPT, REVERT, FINISH_REVERT };
static enum decision decide(const journal *j,bool match,bool passed,bool software)
{
    switch(j->phase) {
    case INSTALLING:
        if(j->role==PROVISION) return match?ACCEPT:WRITE_NEXT;
        /* Never retry a dispatcher write from the boot path. */
        if(j->role==RS_SCOPE) return match?ACCEPT:MAINTENANCE;
        return match && software ? TRY_ONCE:REVERT;
    case TRIAL_SET: return match && passed && software ? ACCEPT:REVERT;
    case RESTORING: return match?FINISH_REVERT:MAINTENANCE;
    case GOOD_SET: return match?NORMAL_BOOT:MAINTENANCE;
    case REJECTED_SET: case STAGED_SET: return NORMAL_BOOT;
    default: return MAINTENANCE;
    }
}
