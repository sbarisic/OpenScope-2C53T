/* DLK2. Offsets seen by the pinned engine always refer to the prepared
 * IWAD. USB, the allocation journal and slot checks use physical addresses. */
#include "packed_game.h"
#include <string.h>
#ifndef STORE_HOST
#include "watchdog.h"
#include "platform.h"
#else
#include "store_host.h"
#endif

#if defined(DOOM_GPU)
#define HOT_READ __attribute__((section(".text.fast.packed")))
#else
#define HOT_READ
#endif

enum { BLOCK=128, PAGE=4096, MAGIC=0x324b4c44 };
typedef struct {
    uint32_t magic,size,crc,base,pages,total,block,check;
} header_t;
_Static_assert(sizeof(header_t)==32,"DLK2 layout");
static header_t h;
static struct { unsigned start,end,physical; } run[2];
HOT_READ bool packed_direct(unsigned address)
{
    return !packed_active() || (run[0].physical && address>=run[0].physical);
}
typedef struct {
    unsigned number, start;
    uint16_t offset[33];
    bool raw;
} page_t;
// Adjacent wall tiers often alternate two pages on every column. Keep
// metadata separate from the byte cache so sprite reads do not evict it.
static page_t pages[4];
static unsigned victim;
static struct { uint32_t tag; uint8_t data[BLOCK]; } blocks[4];
// Retain the last exact encoded block. A content comparison is essential:
// the engine alternates buffers and can modify a composite in place.
static uint8_t encoded[BLOCK], decoded[BLOCK];
static unsigned saved;

HOT_READ bool link_decode(const uint8_t *in,unsigned bytes,uint8_t *out,unsigned n)
{
    uint8_t last=0;
    for(unsigned i=0;i<n;) {
        if(!bytes) return false;
        unsigned bits=*in++;
        bytes--;
        if(!i && (bits&1)) return false;
        // Fast path for full groups. At most eight literals can be read.
        if(bytes>=8 && n-i>=8) {
            const uint8_t *start=in;
            for(unsigned j=0;j<8;j++,bits>>=1) {
                if(!(bits&1)) last=*in++;
                out[i+j]=last;
            }
            bytes-=in-start;
            i+=8;
            continue;
        }
        for(unsigned j=0;j<8 && i<n;j++,i++,bits>>=1) {
            if(!(bits&1)) {
                if(!bytes) return false;
                last=*in++;
                bytes--;
            }
            out[i]=last;
        }
        if(bits) return false;
    }
    return !bytes;
}
static unsigned plane_at;
void packed_flat(unsigned at) { plane_at=at; }
static unsigned forward_span(const uint8_t *data,uint8_t *dst);
unsigned packed_forward(const uint8_t *data,unsigned n,uint8_t *dst)
{
    if(n==2*BLOCK) return forward_span(data,dst);
    if(n!=BLOCK || !saved || memcmp(data,decoded,n)) return 0;
    memcpy(dst,encoded,saved);
    return saved;
}
HOT_READ bool packed_active(void) { return h.magic==MAGIC; }

static page_t *locate(unsigned number,unsigned size)
{
    for(unsigned i=0;i<4;i++) if(pages[i].number==number) return pages+i;
    page_t *page=pages+(victim++&3);
    uint32_t range[2];
    page->number=~0u;
    unsigned first=sizeof(h)+h.base+4*(h.pages+1);
    if(number>=h.pages || !game_get(GAME+sizeof(h)+h.base+4*number,range,8) ||
       range[0]<first || range[1]>h.total || range[0]>=range[1] ||
       (!number && range[0]!=first) || (number+1==h.pages && range[1]!=h.total)) return false;
    unsigned bytes=range[1]-range[0];
    page->start=GAME+range[0];
    page->raw=bytes==size;
    if(!page->raw) {
        uint8_t lengths[32];
        if(bytes>size || bytes<=32 || !game_get(page->start,lengths,32)) return false;
        unsigned cursor=32;
        page->offset[0]=cursor;
        for(unsigned i=0;i<32;i++) {
            unsigned n=i*BLOCK>=size?0:size-i*BLOCK;
            if(n>BLOCK) n=BLOCK;
            if(lengths[i]>n || (!lengths[i] && n)) return false;
            cursor+=lengths[i];
            page->offset[i+1]=cursor;
        }
        if(cursor!=bytes) return false;
    }
    page->number=number;
    return page;
}

// A 256-byte plane upload can concatenate two PC-encoded 128-byte
// streams. A second leading literal is valid at an eight-pixel boundary.
// Only fetch pairs that save more SPI3 bytes than the extra SPI2 read.
static unsigned forward_span(const uint8_t *data,uint8_t *dst)
{
    unsigned at=plane_at;
    plane_at=0;
    if(!packed_active() || at<h.base || at>h.size || 2*BLOCK>h.size-at ||
       (at-h.base)%(2*BLOCK)) return 0;
    unsigned rel=at-h.base;
    if(h.size-at+rel%PAGE<PAGE) return 0;
    const page_t *page=locate(rel/PAGE,PAGE);
    if(!page || page->raw) return 0;
    unsigned i=rel%PAGE/BLOCK;
    unsigned first=page->offset[i], mid=page->offset[i+1], last=page->offset[i+2];
    if(last-first>=BLOCK || !game_get(page->start+first,dst,last-first)) return 0;
    uint8_t tmp[BLOCK];
    if(!link_decode(dst,mid-first,tmp,BLOCK) || memcmp(tmp,data,BLOCK) ||
       !link_decode(dst+(mid-first),last-mid,tmp,BLOCK) || memcmp(tmp,data+BLOCK,BLOCK))
        return 0;
    return last-first;
}

static HOT_READ bool read_bytes(unsigned at,uint8_t *out,unsigned n)
{
    if(at>h.size || n>h.size-at) return false;
    if(at<h.base) {
        unsigned part=h.base-at;
        if(part>n) part=n;
        if(part && !game_get(GAME+sizeof(h)+at,out,part)) return false;
        at+=part; out+=part; n-=part;
    }
    while(n) {
        unsigned rel=at-h.base, within=rel%PAGE, size=h.size-at+within;
        if(size>PAGE) size=PAGE;
        const page_t *page=locate(rel/PAGE,size);
        if(!page) return false;
        unsigned part=size-within;
        if(part>n) part=n;
        if(page->raw) {
            if(!game_get(page->start+within,out,part)) return false;
        } else {
            unsigned block=within/BLOCK, skip=within%BLOCK;
            unsigned width=size-block*BLOCK;
            if(width>BLOCK) width=BLOCK;
            if(part>width-skip) part=width-skip;
            unsigned a=page->start+page->offset[block];
            unsigned bytes=page->offset[block+1]-page->offset[block];
            if(bytes==width) {
                if(!game_get(a+skip,out,part)) return false;
            } else {
                unsigned idx=(rel/BLOCK^(rel/PAGE))&3;
                if(blocks[idx].tag!=a) {
                    saved=0;
                    if(!game_get(a,encoded,bytes) || !link_decode(encoded,bytes,decoded,width)) return false;
                    if(width==BLOCK) saved=bytes;
                    memcpy(blocks[idx].data,decoded,width);
                    blocks[idx].tag=a;
                }
                memcpy(out,blocks[idx].data+skip,part);
            }
        }
        out+=part; at+=part; n-=part;
    }
    return true;
}

HOT_READ bool packed_read(unsigned at,void *out,unsigned n)
{
    bool ok=false;
    if(packed_active()) {
        for(unsigned i=0;i<2;i++) {
            if(at>=run[i].start && at<run[i].end && n<=run[i].end-at) {
                ok=game_get(run[i].physical+(at-run[i].start),out,n);
                goto done;
            }
        }
        ok=read_bytes(at,out,n);
    }
done:
#ifndef STORE_HOST
    if(!ok) game_fail("Game block read error");
#endif
    return ok;
}

// Verify the decoded stream before using its identity for preferences or saves.
bool packed_open(game_file_t file, game_file_t *logical)
{
    h.magic=0; saved=0; plane_at=0;
    memset(run,0,sizeof run);
    for(unsigned i=0;i<4;i++) pages[i].number=~0u;
    for(unsigned i=0;i<4;i++) blocks[i].tag=~0u;
    header_t t;
    if(file.size<sizeof t || file.size>STATE-GAME || !game_get(GAME,&t,sizeof t)) return false;
    if(t.magic!=MAGIC) {
        *logical=file;
        return t.magic==0x44415749;
    }
    if(t.total!=file.size || t.size>STATE-GAME || t.base<12 || t.base>=t.size ||
       t.block!=BLOCK || t.pages!=(t.size-t.base+PAGE-1)/PAGE ||
       sizeof(t)+t.base+4*(t.pages+1)>t.total || t.check!=game_crc(0,&t,28)) return false;
    unsigned tail, index=sizeof(t)+t.base+4*t.pages;
    if(!game_get(GAME+index,&tail,4) || tail<=index+4 || tail>t.total) return false;
    if(tail<t.total) {
        uint32_t r[5];
        if(t.total-tail<sizeof r || !game_get(GAME+tail,r,sizeof r) ||
           r[0]!=0x324e5552 || r[1]<t.base || r[1]>r[2] || r[2]>r[3] ||
           r[3]>=r[4] || r[4]>t.size ||
           (r[2]-r[1])+(r[4]-r[3])!=t.total-tail-sizeof r) return false;
        unsigned p=GAME+tail+sizeof r;
        for(unsigned i=0;i<2;i++) {
            run[i].physical=p;
            run[i].start=r[1+2*i];
            run[i].end=r[2+2*i];
            p+=run[i].end-run[i].start;
        }
    }
    h=t;
    h.total=tail;
    uint8_t buf[512], direct[512];
    uint32_t crc=0;
    for(unsigned i=0;i<h.size;i+=sizeof buf) {
        unsigned n=h.size-i;
        if(n>sizeof buf) n=sizeof buf;
        if(!read_bytes(i,buf,n) || (!i && memcmp(buf,"IWAD",4))) {
            h.magic=0; return false;
        }
        // Never trust the direct copy until it agrees byte-for-byte with
        // the independently decoded stream, including partial end blocks.
        for(unsigned k=0;k<2;k++) {
            unsigned start=run[k].start>i?run[k].start:i;
            unsigned end=run[k].end<i+n?run[k].end:i+n;
            if(start<end && (!game_get(run[k].physical+(start-run[k].start),direct,end-start)
                     || memcmp(direct,buf+(start-i),end-start))) {
                h.magic=0;
                return false;
            }
        }
        crc=game_crc(crc,buf,n);
        watchdog_feed();
    }
    if(crc!=h.crc) { h.magic=0; return false; }
    *logical=(game_file_t){h.size,crc};
    return true;
}
