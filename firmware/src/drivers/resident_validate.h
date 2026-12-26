#pragma once
static const uint32_t bases[]=RS_BASES, capacities[]=RS_SIZES,abis[]=RS_ABIS;
static unsigned header_at(unsigned id) {return id==RS_SCOPE||id==RS_RADIO ? 512:0;}
static bool header_ok(unsigned id,const rs_header *h)
{
    if(id>=5 || h->magic!=RS_MAGIC || h->board!=0x2c53 || h->layout!=2 ||
       h->id!=id || h->abi!=abis[id] || h->base!=bases[id] || h->codec ||
       !h->build[0] || (uint8_t)h->build[0]==255 || h->commit!=RS_COMMIT ||
       h->size>capacities[id] || (h->size&1) ||
       (header_at(id) ? h->size<8192 : h->size!=128+RS_WIRE)) return false;
    for(unsigned j=0;j<sizeof h->reserved;++j) if(h->reserved[j]) return false;
    return h->check==~fwl_crc32_update(~0u,(const void*)h,120);
}
static bool vector_ok(const uint32_t *v,const rs_header *h)
{
    return v[0]==RS_STACK && (v[1]&1) && v[1]>h->base+640 && v[1]<h->base+h->size;
}
bool rs_valid(unsigned id)
{
    if(id>=5) return false;
    const uint8_t *p=rs_internal(id);
    unsigned off=header_at(id);
    const rs_header *h=(const void*)(p+off);
    if(!header_ok(id,h) || (off && !vector_ok((const void*)p,h))) return false;
    uint32_t crc=fwl_crc32_update(~0u,p,off);
    return ~fwl_crc32_update(crc,p+off+128,h->size-off-128)==h->crc;
}
