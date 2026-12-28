#pragma once
/* Two journal sectors per cache. The older committed set is not edited.
 * Each state change consumes a new, independently committed record. */
enum { EMPTY_SET, STAGED_SET, INSTALLING, TRIAL_SET, RESTORING, REJECTED_SET, GOOD_SET, PREPARING };
enum { PROVISION=(1u<<RS_COUNT)-1, ENTRIES=32, PAYLOAD=8192 };
typedef struct {
    uint32_t magic,generation,slot,role,phase,seq,tx,reason;
    uint32_t digest[8],attempt,trials,pad[12],crc,commit;
} journal;
_Static_assert(sizeof(journal)==128,"journal");
static bool update_role(unsigned i) {return i && i<=PROVISION;}
static uint32_t cache_addr(unsigned slot,unsigned id)
{
    static const unsigned offsets[]=RS_CACHES;
    return fwl_slot_base(slot)+offsets[id];
}
static bool entry_valid(const journal *e,unsigned slot)
{
    return e->magic==RS_MAGIC && e->commit==RS_COMMIT && e->generation &&
        e->slot==slot && e->seq && e->seq<=ENTRIES && e->tx &&
        update_role(e->role) &&
        e->phase>=STAGED_SET && e->phase<=PREPARING &&
        e->crc==~fwl_crc32_update(~0u,(const void*)e,120);
}
static bool scan_slot(unsigned slot,journal *out)
{
    *out=(journal){0};
    for(unsigned copy=0;copy<2;copy++) {
        for(unsigned j=0;j<ENTRIES;j++) {
            journal x;
            if(fwl_w25q_read(fwl_slot_base(slot)+copy*4096+j*128,(void*)&x,128)) return false;
            if(!entry_valid(&x,slot) || x.seq!=j+1) continue;
            if(out->seq && (x.generation!=out->generation || x.tx!=out->tx)) return false;
            if(x.seq==out->seq && memcmp(&x,out,128)) return false;
            if(x.seq>out->seq) *out=x;
        }
    }
    return true;
}
static bool record_phase(journal *e,unsigned phase)
{
    /* Skip torn pages instead of ever trying to set a NOR bit back to 1. */
    for(;e->seq<ENTRIES;++e->seq) {
        uint8_t bytes[128]; bool empty=true;
        for(unsigned c=0;c<2;c++) {
            if(fwl_w25q_read(fwl_slot_base(e->slot)+4096*c+128*e->seq,bytes,128)) return false;
            for(unsigned k=0;k<128;k++) if(bytes[k]!=255) empty=false;
        }
        if(empty) break;
    }
    if(e->seq>=ENTRIES) return false;
    e->phase=phase;
    e->seq++;
    e->crc=~fwl_crc32_update(~0u,(const void*)e,120);
    e->commit=RS_COMMIT;
    if(!entry_valid(e,e->slot)) return false;
    for(unsigned copy=0;copy<2;copy++) {
        journal verify;
        uint32_t p=fwl_slot_base(e->slot)+copy*4096+(e->seq-1)*128;
        if(fwl_w25q_write(p,(const void*)e,124) ||
           fwl_w25q_write(p+124,(const uint8_t*)e+124,4) ||
           fwl_w25q_read(p,(void*)&verify,128) || memcmp(e,&verify,128)) return false;
    }
    return true;
}
static bool cached(unsigned slot,unsigned id,rs_header *h,uint32_t *digest)
{
    if(slot>1 || id>=RS_COUNT) return false;
    unsigned src=cache_addr(slot,id),skip=header_at(id);
    if(fwl_w25q_read(src+skip,(void*)h,sizeof *h) || !header_ok(id,h)) return false;
    uint32_t whole=~0u,payload=~0u;
    for(unsigned j=0;j<h->size;j+=512) {
        unsigned n=h->size-j;
        if(n>512) n=512;
        if(fwl_w25q_read(src+j,fwl_buf,n)) return false;
#ifndef RS3_ARCADE
        if(!j && id==RS_LIBRARY && !directory_ok((const void*)(fwl_buf+128),h)) return false;
        if(j==512 && id==RS_LIBRARY && !fonts_ok(fwl_buf,h)) return false;
#endif
        if(!j && skip && !vector_ok((const void*)fwl_buf,h)) return false;
        whole=fwl_crc32_update(whole,fwl_buf,n);
        unsigned omit=j==skip?128:0;
        payload=fwl_crc32_update(payload,fwl_buf+omit,n-omit);
        rs_feed();
    }
    *digest=~whole;
    if(h->crc!=~payload) return false;
#ifdef RS3_ARCADE
    return !h->codec;
#else
    return !h->codec || wire_ok(src+128,h);
#endif
}
static bool cache_intact(const journal *e)
{
    if(!entry_valid(e,e->slot)) return false;
    for(unsigned i=0;i<RS_COUNT;i++) {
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
    for(unsigned i=0;i<RS_COUNT;i++) {
        rs_feed();
        if(!(except & (1u<<i)) && !matches(e,i)) return false;
    }
    return true;
}
