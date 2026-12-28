#pragma once
static unsigned pos,part,erased,index3;
static const unsigned order3[]=RS_ORDER;
static bool receiving;
static bool append_data(const uint8_t *p,unsigned n)
{
    uint32_t dst=cache_addr(candidate.slot,part)+pos;
#ifdef RS3_ARCADE
    if(dst+n>fwl_slot_base(candidate.slot)+ARC_SPAN) return false;
#endif
    if(!n || n>512 || pos>capacities[part]-n || dst<erased-4096 ||
       dst+n>fwl_slot_base(candidate.slot)+FWL_SLOT_SPAN-5u*4096u) return false;
    while(dst+n>erased) {
        if(fwl_w25q_erase(erased,4096)) return false;
        erased+=4096;
        rs_feed();
    }
    if(fwl_w25q_write(dst,p,n)) return false;
    pos+=n;
    return true;
}
static bool copy_peers(void)
{
    for(;index3<RS_COUNT;index3++) {
        part=order3[index3];
        erased=cache_addr(candidate.slot,part);
        if(candidate.role & (1u<<part)) break;
        if(!rs_valid(part)) return false;
        const uint8_t *src=rs_internal(part);
        const rs_header *h=(const void*)(src+header_at(part));
        while(pos<h->size) {
            unsigned n=h->size-pos;
            if(!append_data(src+pos,n>512?512:n)) return false;
        }
        candidate.digest[part]=~fwl_crc32_update(~0u,src,pos);
        pos=0;
    }
    return true;
}
static bool begin(unsigned tx,unsigned role,unsigned gen,const rs_header *h)
{
    if(receiving || !tx || !inventory() || latest!=gen || gen==UINT32_MAX ||
       !update_role(role)) return false;
    /* A failed very first trial has no RS3 set to roll back to.
     * Permit full re-provisioning only into the failed slot, and only
     * after validating the retained recovery copy again. */
    if(candidate.phase>=INSTALLING && candidate.phase<=RESTORING &&
       (current.generation || candidate.phase!=RESTORING || candidate.role!=PROVISION))
        return false;
    if(!current.generation) {
        if(role!=PROVISION || !legacy_good() || (latest && legacy_slot==candidate.slot)) return false;
    } else if(!cache_intact(&current) || !peers(&current,0)) return false;
    for(unsigned i=0;i<RS_COUNT;i++) {
        if(!header_ok(i,h+i)) return false;
        if(!(role&(1u<<i)) && memcmp(h+i,rs_internal(i)+header_at(i),128)) return false;
    }
    candidate=(journal){.magic=RS_MAGIC,.generation=gen+1,.slot=current.generation?1-current.slot:1-legacy_slot,
        .tx=tx,.role=role};
    erased=fwl_slot_base(candidate.slot);
    for(unsigned i=0;i<2;i++,erased+=4096) if(fwl_w25q_erase(erased,4096)) return false;
    if(!current.generation && !record_phase(&candidate,PREPARING)) return false;
    pos=index3=0;
    receiving=copy_peers();
    return receiving;
}
static uint32_t last_offset,last_part,last_length;
static rs_header announced[RS_COUNT];
static bool chunk(unsigned tx,unsigned id,unsigned offset,const uint8_t *data,unsigned length)
{
    if(!receiving || candidate.tx!=tx || id>=RS_COUNT || !(candidate.role&(1u<<id)) || !length || length>512) return false;
    if(last_length==length && id==last_part && offset==last_offset)
        return !fwl_w25q_read(cache_addr(candidate.slot,id)+offset,fwl_buf,length) &&
               !memcmp(fwl_buf,data,length);
    if(index3>=RS_COUNT || id!=part || offset!=pos || length>announced[id].size-pos || !append_data(data,length))
        return false;
    last_length=length; last_offset=offset; last_part=id;
    if(pos==announced[id].size) {
        rs_header h;
        if(!cached(candidate.slot,id,&h,&candidate.digest[id]) ||
           memcmp(&h,announced+id,128)) {receiving=false;return false;}
        pos=0; ++index3;
        if(!copy_peers()) {receiving=false;return false;}
    }
    return true;
}
static bool verify(unsigned tx)
{
    if(!receiving || index3!=RS_COUNT || candidate.tx!=tx) return false;
    receiving=false;
    for(unsigned i=0;i<RS_COUNT;i++) {
        uint32_t crc;
        rs_header h;
        if(!cached(candidate.slot,i,&h,&crc) || crc!=candidate.digest[i]) return false;
    }
    if(!record_phase(&candidate,STAGED_SET)) return false;
    latest=candidate.generation;
    return true;
}
static bool apply(unsigned tx,unsigned gen,unsigned role)
{
    if(receiving || !inventory() || candidate.phase!=STAGED_SET ||
        candidate.tx!=tx || candidate.generation!=gen || candidate.role!=role ||
        !cache_intact(&candidate)) return false;
    if(current.generation) {
        if(!cache_intact(&current) || !peers(&current,0) || !peers(&candidate,role)) return false;
    } else if(role!=PROVISION || !legacy_good() || legacy_slot==candidate.slot) return false;
    return record_phase(&candidate,INSTALLING);
}
