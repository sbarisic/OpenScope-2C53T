#pragma once
#include <string.h>
static const uint32_t bases[]=RS_BASES, capacities[]=RS_SIZES,abis[]=RS_ABIS;
static unsigned header_at(unsigned id)
{
#ifdef RS3_ARCADE
    (void)id;
    return 512;
#else
    return id==RS_SCOPE || id==RS_RADIO || id==RS_CAN_APP ? 512:0;
#endif
}
static bool header_ok(unsigned id,const rs_header *h)
{
    if(id>=RS_COUNT || h->magic!=RS_MAGIC || h->board!=0x2c53 || h->layout!=3 ||
       h->id!=id || h->abi!=abis[id] || h->base!=bases[id] || !h->build[0] ||
       h->commit!=RS_COMMIT || h->size>capacities[id] || (h->size&1) ||
       h->check!=~fwl_crc32_update(~0u,(const void*)h,120)) return false;
    for(unsigned j=0;j<sizeof h->reserved;j++) if(h->reserved[j]) return false;
#ifdef RS3_ARCADE
    return h->size>=8192 && !(h->size&3) && !h->codec && !h->raw && !h->wire_crc &&
        !h->first && !h->second && !h->api && !h->features && !h->need && !h->iface;
#else
    if(header_at(id) || id==RS_LIBRARY) {
        unsigned mask=id==RS_SCOPE ? 6 : id==RS_RADIO ? 16 : id==RS_CAN_APP ? 128:0;
        return h->size>=8192 && !h->codec && !h->raw && !h->wire_crc &&
            !h->first && !h->second && h->api==RS_ABI_5 && h->features==15 &&
            h->need==mask && h->iface==(mask?abis[id]:0);
    }
    if(!h->first || !h->second || h->first>h->size || h->second>h->size) return false;
    unsigned n=h->first+h->second;
    return h->raw==RS_WIRE && h->codec==1 && h->size==128+n+(n&1) &&
        !h->api && !h->features && !h->need && !h->iface;
#endif
}
static bool vector_ok(const uint32_t *v,const rs_header *h)
{
    return v[0]==RS_STACK && (v[1]&1) && v[1]>h->base+640 && v[1]<h->base+h->size;
}
#ifndef RS3_ARCADE
static bool directory_ok(const uint32_t *p,const rs_header *h)
{
    if(p[0]!=0x3342494c || p[1]!=RS_ABI_5 || p[2]!=15 || p[3]!=128) return false;
#define RS_API(fn) +1
    enum { count=0
#include "rs3_exports.def"
    };
#undef RS_API
    for(unsigned i=4;i<4+count;i++)
        if(!(p[i]&1) || p[i]<RS_BASE_5+796 || p[i]>=RS_BASE_5+h->size) return false;
    return true;
}
static bool fonts_ok(const uint8_t *p,const rs_header *h)
{
    /* The library publishes six 28-byte descriptors in its second sector.
     * Their pointers are absolute flash addresses on this hard-float ABI. */
    static const unsigned offsets[]={0,32,64,192,224,256};
    for(unsigned j=0;j<6;j++) {
        const uint8_t *q=p+offsets[j];
        unsigned count=q[3];
        if(!q[0] || q[1]>q[2] || !count || q[24]>count || q[25]>2) return false;
        unsigned widths[]={1,2*count,count,count,1u+q[2]-q[1]};
        for(unsigned i=0;i<5;i++) {
            uint32_t addr;
            memcpy(&addr,q+4+4*i,4);
            if(addr<RS_BASE_5+608 || addr>RS_BASE_5+h->size-widths[i]) return false;
        }
    }
    return true;
}
#endif
bool rs_valid(unsigned id)
{
    if(id>=RS_COUNT) return false;
    const uint8_t *p=(const void*)(uintptr_t)bases[id];
    unsigned off=header_at(id);
    const rs_header *h=(const void*)(p+off);
    if(!header_ok(id,h) || (off && !vector_ok((const void*)p,h))) return false;
#ifndef RS3_ARCADE
    if(id==RS_LIBRARY && (!directory_ok((const void*)(p+128),h) || !fonts_ok(p+512,h))) return false;
#endif
    uint32_t crc=fwl_crc32_update(~0u,p,off);
    return ~fwl_crc32_update(crc,p+off+128,h->size-off-128)==h->crc;
}
