/* Two complete snapshots. The header occupies the first sector. Writing
 * the commit word last keeps the previously verified snapshot available
 * after any interrupted operation. Unknown data never authorizes erase. */
#include "awg_store.h"
#ifdef RS3
#include "rs3_map.h"
#else
#include "resident_map.h"
#endif
#include <string.h>
#ifndef AW_STORE_TEST
#include "flash_fs.h"
#include "resident.h"
#include "fw_loader.h"
#include "awg_output.h"
#include "signal_gen.h"
static bool read_bytes(uint32_t a,void *v,unsigned n)
{
    return flash_fs_raw_read_bytes(a,v,n)==FLASH_FS_OK;
}
static bool ready(void)
{
    uint8_t m,t,c;
    return !aw_busy() && !gen_fsk_active() && !siggen_get_config()->output_enabled &&
        !fw_loader_active() && !rs_can_write() && !rs_testing() &&
        flash_fs_raw_read_jedec(&m,&t,&c)==FLASH_FS_OK && (m==0xef || m==0x5e) &&
        t==0x40 && c==0x18;
}
#else
extern bool read_bytes(uint32_t,void *,unsigned);
static bool ready(void) { return true; }
#endif

#define MAGIC 0x31475741u
#define COMMIT 0x314b4f41u
#define FORMAT (0x10000u+sizeof(aw_program))
#define PAYLOAD(i) (4096u+1024u*(i))
_Static_assert(RS_BASE_4+RS_SIZE_4-RS_BASE_0+8192<=FWL_SLOT_SPAN-AW_BANK,"GEN layout");
_Static_assert(sizeof(aw_program)==920,"change format when changing wire layout");
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error GEN storage requires little-endian fields
#endif
typedef struct { uint32_t magic,format,seq,mask,crc,commit; } header;
typedef struct { char name[AW_NAME]; uint32_t crc; } entry;
static volatile bool busy;
bool aw_library_busy(void) {return busy;}
static uint32_t hash(uint32_t x,const void *data,unsigned n)
{
    const uint8_t *b=data;
    while (n--) {
        x^=*b++;
        for (int i=0;i<8;i++) x=(x>>1)^((0u-(x&1))&0xedb88320u);
    }
    return x;
}
static bool transfer(uint32_t a,uint32_t dst,unsigned size,uint32_t *crc)
{
    uint8_t buf[128];
    while (size) {
        unsigned n=size>sizeof buf?sizeof buf:size;
        if (!read_bytes(a,buf,n)) return false;
        if (!crc) {
            for (unsigned j=0;j<n;j++) if (buf[j]!=255) return false;
        } else *crc=hash(*crc,buf,n);
        if (dst && !aw_flash_change(dst,buf,n)) return false;
        if (dst) dst+=n;
        a+=n;
        size-=n;
    }
    return true;
}
static uint32_t dir(uint32_t a,unsigned i) {return a+64+i*sizeof(entry);}
/* <0 unknown or I/O error, 0 empty, 1 valid, 2 owned but torn. */
static int inspect(uint32_t a,header *h)
{
    if (!read_bytes(a,h,sizeof *h)) return -1;
    if (h->magic!=MAGIC || h->format!=FORMAT)
        return transfer(a,0,AW_BANK,NULL)?0:-1;
    if (h->commit!=COMMIT || !h->seq || h->mask>>AW_SLOTS) return 2;
    uint32_t crc=hash(~0u,h,16);
    for (unsigned i=0;i<AW_SLOTS;i++) if (h->mask&(1u<<i)) {
        entry e;
        uint32_t v=~0u;
        if (!read_bytes(dir(a,i),&e,sizeof e) ||
            !transfer(a+PAYLOAD(i),0,sizeof(aw_program),&v)) return -1;
        if (e.name[AW_NAME-1] || !e.name[0] || e.crc!=v) return 2;
        crc=hash(crc,&e,sizeof e);
    }
    return h->crc==crc?1:2;
}
static const char *run(unsigned op,unsigned slot,aw_program *p,char *name,unsigned *used)
{
    header a,b;
    uint32_t src=FWL_SLOT_B-AW_BANK,dst=src+FWL_SLOT_SPAN;
    int x=inspect(src,&a),y=inspect(dst,&b);
    if (x==1 && y==1 && a.seq==b.seq) return "Ambiguous library";
    if (y==1 && (x!=1 || b.seq>a.seq)) {
        a=b; x=1; dst=src; src+=FWL_SLOT_SPAN;
    }
    if (x!=1) {
        if (x<0 || y<0 || (x==2 && y==2)) return "Library unreadable";
        if (x==2) { dst=src; src+=FWL_SLOT_SPAN; }
        a=(header){MAGIC,FORMAT,0,0,0,0};
    }
    *used=__builtin_popcount(a.mask);
    unsigned bit=1u<<slot;
    if (op!=AW_SAVE && !(a.mask&bit)) {name[0]=0; return "Empty slot";}
    if (op==AW_INFO || op==AW_LOAD) {
        if (!read_bytes(dir(src,slot),name,AW_NAME)) return "Read failed";
        name[AW_NAME-1]=0;
        if (op==AW_LOAD) {
            unsigned bad;
            entry e;
            if (!read_bytes(dir(src,slot),&e,sizeof e) ||
                !read_bytes(src+PAYLOAD(slot),p,sizeof *p) ||
                hash(~0u,p,sizeof *p)!=e.crc || aw_compile(p,&bad)) {
                aw_default(p); return "Invalid program";
            }
        }
        return NULL;
    }
    if (a.seq==UINT32_MAX || (op!=AW_DELETE && (!*name || name[AW_NAME-1])))
        return "Invalid name / version";
    if (inspect(dst,&b)<0) return "Protected storage";
    a.seq++;
    a.mask=op==AW_DELETE?a.mask&~bit:a.mask|bit;
    a.crc=hash(~0u,&a,16);
    a.commit=COMMIT;
    /* Erase directory last to retain the ownership signature. */
    for (unsigned k=AW_BANK;k;k-=4096)
        if (!aw_flash_change(dst+k-4096,NULL,4096)) return "Erase failed";
    if (!aw_flash_change(dst,&a,16)) return "Header failed";
    for (unsigned i=0;i<AW_SLOTS;i++) if (a.mask&(1u<<i)) {
        entry e;
        if (op==AW_SAVE && i==slot) {
            e.crc=hash(~0u,p,sizeof *p);
            if (!aw_flash_change(dst+PAYLOAD(i),p,sizeof *p)) return "Save failed";
        } else {
            uint32_t v=~0u;
            if (!read_bytes(dir(src,i),&e,sizeof e) ||
                !transfer(src+PAYLOAD(i),dst+PAYLOAD(i),sizeof *p,&v) || v!=e.crc)
                return "Copy failed";
        }
        if (i==slot) memcpy(e.name,name,AW_NAME);
        if (!aw_flash_change(dir(dst,i),&e,sizeof e)) return "Directory failed";
        a.crc=hash(a.crc,&e,sizeof e);
    }
    if (!aw_flash_change(dst+16,&a.crc,4) || !aw_flash_change(dst+20,&a.commit,4)
        || inspect(dst,&b)!=1) return "Verify failed";
    *used=__builtin_popcount(a.mask);
    return NULL;
}
const char *aw_store(unsigned op,unsigned index,aw_program *p,char name[AW_NAME],unsigned *used)
{
    if (op>AW_RENAME || index>=AW_SLOTS || busy || !ready()) return "Stop GEN first";
    unsigned bad;
    if (op==AW_SAVE && aw_compile(p,&bad)) return "Invalid program";
    busy=true;
    const char *r=run(op,index,p,name,used);
    busy=false;
    return r;
}
