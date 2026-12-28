/* Small RFC 1951 reader for build-generated assets in the checked image.
 * No allocation or recursion. Scratch is leased at boot, never at capture
 * time. Each member is independent and expands to at most 64 KiB. */
#include "boot_asset.h"
#include "shared_mem.h"
#include <string.h>

#if !defined(RS3) || defined(RS3_LIBRARY) || defined(RS3_MANAGER)
typedef struct {
    uint16_t count[16], symbol[288];
} tree;
typedef struct {
    tree lit, dist;
    uint8_t lengths[320], out[65536];
    const uint8_t *p, *end;
    unsigned bits, have;
    bool bad;
} workspace;
_Static_assert(sizeof(workspace)<=SHMEM_POOL_SIZE,"asset scratch");

static unsigned take(workspace *w, unsigned n)
{
    while (w->have<n) {
        if (w->p==w->end) { w->bad=true; return 0; }
        w->bits|=(unsigned)*w->p++ << w->have;
        w->have+=8;
    }
    unsigned x=w->bits & ((1u<<n)-1);
    w->have-=n;
    w->bits>>=n;
    return x;
}

static bool build(tree *t, const uint8_t *length, unsigned n)
{
    uint16_t next[16];
    memset(t->count,0,sizeof t->count);
    for (unsigned i=0;i<n;i++) t->count[length[i]]++;
    unsigned pos=0,space=1;
    for (unsigned i=1;i<=15;i++) {
        space*=2;
        if (t->count[i]>space) return false;
        space-=t->count[i];
        next[i]=pos;
        pos+=t->count[i];
    }
    for (unsigned i=0;i<n;i++)
        if (length[i]) t->symbol[next[length[i]]++]=i;
    return true;
}

static unsigned get_code(workspace *w, const tree *t)
{
    unsigned v=0,pos=0;
    for (unsigned i=1;i<=15;i++) {
        v=2*v+take(w,1);
        if (v<t->count[i]) return t->symbol[pos+v];
        v-=t->count[i];
        pos+=t->count[i];
    }
    w->bad=true;
    return 0;
}

static bool tables(workspace *w, unsigned type)
{
    uint8_t *a=w->lengths;
    unsigned nl=288,nd=32;
    if (type==1) {
        memset(a,8,144); memset(a+144,9,112);
        memset(a+256,7,24); memset(a+280,8,8); memset(a+288,5,32);
    } else {
        static const uint8_t order[]={16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
        nl=257+take(w,5);
        nd=1+take(w,5);
        unsigned nc=4+take(w,4);
        memset(a,0,19);
        for (unsigned i=0;i<nc;i++) a[order[i]]=take(w,3);
        if (nl>286 || !build(&w->lit,a,19)) return false;
        for (unsigned i=0;i<nl+nd;) {
            unsigned k=get_code(w,&w->lit);
            if (w->bad || (!i && k==16)) return false;
            unsigned n=k<16 ? 1 : k==16 ? 3+take(w,2) : k==17 ? 3+take(w,3) : 11+take(w,7);
            if (n>nl+nd-i) return false;
            memset(a+i,k<16 ? k : k==16 ? a[i-1] : 0,n);
            i+=n;
        }
    }
    return a[256] && build(&w->lit,a,nl) && build(&w->dist,a+nl,nd);
}

static bool expand(workspace *w, unsigned expected)
{
    unsigned pos=0,last;
    do {
        last=take(w,1);
        unsigned type=take(w,2);
        if (w->bad || type==3) return false;
        if (!type) {
            w->bits=w->have=0;
            unsigned n=take(w,16);
            if (take(w,16)!=(n^65535) || w->bad || n>expected-pos ||
                n>(unsigned)(w->end-w->p)) return false;
            memcpy(w->out+pos,w->p,n);
            w->p+=n;
            pos+=n;
            continue;
        }
        if (!tables(w,type)) return false;
        for (;;) {
            unsigned k=get_code(w,&w->lit);
            if (w->bad || k>285) return false;
            if (k==256) break;
            if (k<256) {
                if (pos>=expected) return false;
                w->out[pos++]=k;
                continue;
            }
            k-=257;
            unsigned n=k+3;
            if (k==28) n=258;
            else if (k>=8) {
                unsigned e=k/4-1;
                n=3+((4+(k&3))<<e)+take(w,e);
            }
            unsigned d=get_code(w,&w->dist);
            if (d>=30) return false;
            unsigned back=d+1;
            if (d>=4) {
                unsigned e=d/2-1;
                back=1+((2+(d&1))<<e)+take(w,e);
            }
            if (w->bad || back>pos || n>expected-pos) return false;
            while (n--) { w->out[pos]=w->out[pos-back]; pos++; }
        }
    } while (!last);
    return pos==expected && w->p==w->end;
}

const uint8_t *rs_unpack(void *scratch,const uint8_t *data,unsigned len,unsigned expected)
{
    workspace *w=scratch;
    if (!w || expected>sizeof w->out) return NULL;
    w->p=data;
    w->end=data+len;
    w->bits=w->have=0;
    w->bad=false;
    return expand(w,expected) ? w->out : NULL;
}
#else
#include "rs3_services.h"
#endif

#if !defined(RS3_LIBRARY) && !defined(RS3_MANAGER)
const uint8_t *boot_unpack(const uint8_t *data,unsigned len,unsigned expected)
{
    if (!shared_mem_is_free()) return NULL;
    void *w=shared_mem_acquire(SHMEM_OWNER_DECODE);
    if (!w) return NULL;
    const uint8_t *p=rs_unpack(w,data,len,expected);
    if (!p) shared_mem_release();
    return p;
}
#endif
