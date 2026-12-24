/* Single contiguous FAT12 file on the 2C53T. Raw addresses are private to
 * this module. Only the first sector of each FAT and the second root sector
 * need changing for this geometry. The second FAT sector must still match.
 * The 4 KiB scratch space belongs to the idle display during maintenance. */
#include "store.h"
#include "packed_game.h"
#include <string.h>
#ifndef STORE_HOST
#include "flash_fs.h"
#include "watchdog.h"
#else
#include "store_host.h"
#endif

enum { FAT = 0x201000, COPY = 0x203000, ROOT = 0x206000,
       FIRST = (GAME-VOLUME)/SECTOR - 7, STOP = (END_GAME-VOLUME)/SECTOR - 7,
       INDEX = JOURNAL + 4*SECTOR, HEADER = JOURNAL + 5*SECTOR,
       MAGIC = 0x314d444f, ACTIVE = 0x314e524a };
_Static_assert(STOP*3/2 < SECTOR-1 && END_GAME <= 0xd00000, "FAT extent");
static bool mounted, allocating;
static uint32_t permitted = UINT32_MAX;
static game_file_t transfer;
static uint32_t received, rolling, identity;
static const uint32_t meta[] = {COPY, FAT, ROOT};
static const uint8_t file_name[] = "SCOPEE1 DAT";

uint32_t game_crc(uint32_t crc, const void *buf, unsigned len) {
    const uint8_t *p = buf;
    static const uint32_t table[16] = {
        0,0x1db71064,0x3b6e20c8,0x26d930ac,0x76dc4190,0x6b6b51f4,0x4db26158,0x5005713c,
        0xedb88320,0xf00f9344,0xd6d6a3e8,0xcb61b38c,0x9b64c2b0,0x86d3d2d4,0xa00ae278,0xbdbdf21c
    };
    crc = ~crc;
    while (len--) {
        crc ^= *p++;
        crc = (crc>>4) ^ table[crc&15];
        crc = (crc>>4) ^ table[crc&15];
    }
    return ~crc;
}
#ifdef DOOM_GPU
__attribute__((section(".text.fast.packed")))
#endif
bool game_get(uint32_t a, void *p, unsigned n) {
    return flash_fs_raw_read_bytes(a,p,n)==FLASH_FS_OK;
}
/* Further restrict the physical driver to the exact sector lent to this
 * synchronous operation. No USB command accepts a physical write address. */
bool game_write_allowed(uint32_t a, uint32_t n) {
    return n && permitted != UINT32_MAX && (a & ~4095u)==permitted && n<=4096-(a&4095);
}
static bool allowed(uint32_t a) {
    if (allocating) return a==FAT || a==COPY || a==ROOT || (a>=JOURNAL && a<=INDEX);
    return mounted && a>=GAME && a<END_GAME && (a<JOURNAL || a>=HEADER);
}
bool game_erase(uint32_t a) {
    if ((a&4095)||!allowed(a)) return false;
    permitted=a;
    bool ok=flash_fs_raw_sector_erase(a)==FLASH_FS_OK;
    permitted=UINT32_MAX;
    watchdog_feed();
    return ok;
}
bool game_put(uint32_t a,const void *p,unsigned n) {
    if(!allowed(a&~4095u)||!n||n>4096-(a&4095)) return false;
    permitted=a&~4095u;
    bool ok=flash_fs_raw_program(a,p,n)==FLASH_FS_OK;
    permitted=UINT32_MAX;
    watchdog_feed();
    return ok;
}
static bool geometry(void) {
    uint8_t b[64];
    static const uint8_t fmt[]={0,16,1,1,0,2,0,2,0,14,248,2,0};
    return game_get(VOLUME,b,64) && !memcmp(b+11,fmt,sizeof fmt) &&
           game_get(VOLUME+510,b,2) && b[0]==85 && b[1]==170;
}
static unsigned cluster(const uint8_t *p,unsigned i) {
    p+=i*3/2;
    return ((p[0]|(p[1]<<8))>>((i&1)*4))&4095;
}
static unsigned link_for(unsigned i) { return i==STOP-1?4095:i+1; }
static void chain(uint8_t *p) {
    for(unsigned i=FIRST;i<STOP;i++) {
        unsigned k=i*3/2,v=link_for(i);
        if(i&1) { p[k]=(p[k]&15)|(v<<4); p[k+1]=v>>4; }
        else { p[k]=v; p[k+1]=(p[k+1]&240)|(v>>8); }
    }
}
static void entry(uint8_t *p) {
    memset(p,0,32);
    memcpy(p,file_name,11);
    p[11]=0x27; /* hidden, system, read-only, archive */
    p[26]=FIRST&255; p[27]=FIRST>>8;
    uint32_t n=END_GAME-GAME;
    memcpy(p+28,&n,4);
}
static bool check_fat(uint8_t *p,bool busy) {
    uint8_t other[128];
    if(!geometry() || !game_get(FAT,p,SECTOR)) return false;
    for(unsigned i=0;i<SECTOR;i+=sizeof other) {
        if(!game_get(COPY+i,other,sizeof other)||memcmp(p+i,other,sizeof other)) return false;
    }
    for(unsigned i=FIRST;i<STOP;i++) if(cluster(p,i)!=(busy?link_for(i):0)) return false;
    return true;
}
extern uint8_t doom_framebuffer[];
bool game_mount(void) {
    uint8_t *p=doom_framebuffer, expected[32];
    mounted=false;
    entry(expected);
    if(!check_fat(p,true)||!game_get(ROOT,p,SECTOR)) return false;
    for(unsigned k=0;k<SECTOR;k+=32) {
        if(!p[k]) break;
        if(!memcmp(p+k,expected,32)) return mounted=true;
    }
    return false;
}

/* Durable preimages are written before the first shared erase. Resume only
 * with the same original metadata CRC from the host backup. */
typedef struct { uint32_t tag, offset, crc, check; } journal_t;
static bool apply(uint8_t *p,uint32_t expected) {
    journal_t j;
    if(!geometry()||!game_get(INDEX,&j,sizeof j)||j.tag!=ACTIVE||j.offset>SECTOR-32||
       j.offset%32 || j.check!=game_crc(0,&j,12)||j.crc!=expected) return false;
    uint32_t sum=0;
    for(unsigned i=0;i<3;i++) {
        if(!game_get(JOURNAL+i*SECTOR,p,SECTOR)) return false;
        sum=game_crc(sum,p,SECTOR);
    }
    if(sum!=expected) return false;
    for(unsigned i=0;i<3;i++) {
        if(!game_get(JOURNAL+i*SECTOR,p,SECTOR)) return false;
        if(i==2) entry(p+j.offset);
        else chain(p);
        if(!game_erase(meta[i])||!game_put(meta[i],p,SECTOR)) return false;
    }
    return game_erase(INDEX);
}
bool game_repair(uint8_t *p,uint32_t expected) {
    allocating=true;
    bool ok=apply(p,expected);
    allocating=false;
    return ok && game_mount();
}
static bool prepare(uint8_t *p,journal_t *j) {
    if(!check_fat(p,false)||!game_get(ROOT,p,SECTOR)) return false;
    unsigned k;
    for(k=0;k<SECTOR;k+=32) {
        if(!memcmp(p+k,file_name,11)) return false;
        if(!p[k]) break;
    }
    if(k>SECTOR-64 || p[k+32]) return false;
    j->offset=k;
    for(uint32_t a=GAME;a<END_GAME;a+=SECTOR) {
        if(!game_get(a,p,SECTOR)) return false;
        for(unsigned t=0;t<SECTOR;t++) if(p[t]!=255) return false;
        watchdog_feed();
    }
    for(unsigned i=0;i<3;i++) {
        if(!game_get(meta[i],p,SECTOR)||!game_put(JOURNAL+i*SECTOR,p,SECTOR)) return false;
        j->crc=game_crc(j->crc,p,SECTOR);
    }
    j->check=game_crc(0,j,12);
    return game_put(INDEX,j,sizeof *j);
}
bool game_allocate(uint8_t *p) {
    if(game_mount()) return true;
    journal_t j={.tag=ACTIVE};
    allocating=true;
    bool ok=prepare(p,&j);
    allocating=false;
    return ok && game_repair(p,j.crc);
}

typedef struct { uint32_t magic; game_file_t file; uint32_t check; } manifest_t;
static bool manifest(game_file_t *file) {
    manifest_t h;
    if(!mounted||!game_get(HEADER,&h,sizeof h)||h.magic!=MAGIC||
       h.check!=game_crc(0,&h,12)||h.file.size<12||h.file.size>STATE-GAME) return false;
    *file=h.file;
    return true;
}
void game_identity(uint32_t crc) { identity=crc; }
static bool replacing;
bool game_begin(uint32_t length,uint32_t crc) {
    replacing=false;
    game_file_t prev;
    transfer.size=0;
    if(!mounted||manifest(&prev)||length<12||length>STATE-GAME||!game_erase(HEADER)) return false;
    transfer=(game_file_t){length,crc};
    received=rolling=0;
    return true;
}
// A distinct maintenance verb is needed to invalidate a committed game.
// Never touch FAT, save banks, journal, or preferences during replacement.
bool game_replace(uint32_t old_crc,uint32_t size,uint32_t crc) {
    game_file_t old;
    transfer.size=0;
    if(size<32 || size>STATE-GAME || !game_mount()) return false;
    if(manifest(&old) ? old.crc!=old_crc : old_crc!=0) return false;
    if(!game_erase(HEADER)) return false;
    replacing=true;
    transfer=(game_file_t){size,crc};
    received=rolling=0;
    return true;
}
bool game_resume(unsigned off,unsigned n,uint32_t crc) {
    if(!mounted || !replacing || !transfer.size || off!=received || !n ||
       off%SECTOR || n>SECTOR || n>transfer.size-received ||
       (n!=SECTOR && n!=transfer.size-received) ||
       !game_get(GAME+off,doom_framebuffer,n) || game_crc(0,doom_framebuffer,n)!=crc)
        return false;
    rolling=game_crc(rolling,doom_framebuffer,n);
    received+=n;
    return true;
}
bool game_chunk(uint32_t off,const uint8_t *p,unsigned n,uint32_t crc) {
    if(!mounted || off!=received || !n || n>SECTOR || (off%SECTOR) ||
       n>transfer.size-received || (n!=SECTOR && n!=transfer.size-received) ||
       game_crc(0,p,n)!=crc) return false;
    if(!game_erase(GAME+off)||!game_put(GAME+off,p,n)) return false;
    received+=n;
    rolling=game_crc(rolling,p,n);
    return true;
}
bool game_commit(void) {
    if(!transfer.size||received!=transfer.size||rolling!=transfer.crc) return false;
    if(replacing) {
        game_file_t logical;
        uint32_t sum=0;
        for(unsigned i=0;i<transfer.size;i+=SECTOR) {
            unsigned n=transfer.size-i;
            if(n>SECTOR) n=SECTOR;
            if(!game_get(GAME+i,doom_framebuffer,n)) return false;
            sum=game_crc(sum,doom_framebuffer,n);
            watchdog_feed();
        }
        if(sum!=transfer.crc || !packed_open(transfer,&logical)) return false;
    }
    manifest_t h={MAGIC,transfer,0};
    h.check=game_crc(0,&h,12);
    transfer.size=0;
    return game_put(HEADER,&h,sizeof h);
}
bool game_check(game_file_t *out,uint8_t *p) {
    if(!manifest(out)) return false;
    uint32_t crc=0;
    for(unsigned off=0;off<out->size;off+=SECTOR) {
        unsigned n=out->size-off;
        if(n>SECTOR) n=SECTOR;
        if(!game_get(GAME+off,p,n)) return false;
        crc=game_crc(crc,p,n);
        watchdog_feed();
    }
    identity=crc;
    return crc==out->crc;
}

/* Two banks for one logical slot. Pages that have left RAM belong to the
 * inactive bank only. Its header becomes visible strictly after the payload.
 * A new run can always fail or be abandoned without destroying the last save. */
typedef struct {
    uint32_t version, wad, seq, bytes, crc, check;
} record_t;
enum { BANK=0x40000, PREF=HEADER+SECTOR, LIMIT=BANK-SECTOR };
static uint32_t bank, copied, source, prefix, generation, written, sum;
static uint8_t page[SECTOR];
static uint32_t pending;
static bool failed;

static bool valid(uint32_t a,record_t *r,unsigned max) {
    if(!mounted||!game_get(a,r,sizeof *r)||r->version!=0x32565351 || r->wad!=identity ||
       !r->bytes||r->bytes>max||r->check!=game_crc(0,r,20)) return false;
    uint8_t tmp[256];
    uint32_t crc=0;
    for(unsigned off=0;off<r->bytes;off+=sizeof tmp) {
        unsigned n=r->bytes-off;
        if(n>sizeof tmp)n=sizeof tmp;
        if(!game_get(a+(max==LIMIT?SECTOR:sizeof *r)+off,tmp,n)) return false;
        crc=game_crc(crc,tmp,n);
        watchdog_feed();
    }
    return crc==r->crc;
}
static uint32_t newest(bool prefs,record_t *r) {
    const uint32_t a=prefs?PREF:STATE, b=a+(prefs?SECTOR:BANK);
    unsigned max=prefs?SECTOR-sizeof *r:LIMIT;
    record_t u,v;
    bool first=valid(a,&u,max), second=valid(b,&v,max);
    if(first&&(!second||(int32_t)(u.seq-v.seq)>0)) { *r=u; return a; }
    if(second) { *r=v; return b; }
    *r=(record_t){0};
    return 0;
}
static bool finish(uint32_t addr,uint32_t seq,uint32_t len,uint32_t crc) {
    record_t h={0x32565351,identity,seq,len,crc,0};
    h.check=game_crc(0,&h,20);
    return game_put(addr,&h,sizeof h);
}
bool game_load_record(unsigned type,void *data,uint32_t size) {
    record_t r;
    uint32_t a=newest(true,&r);
    return type==1 && a && size==r.bytes && game_get(a+sizeof r,data,size);
}
bool game_save_record(unsigned type,const void *data,uint32_t size) {
    record_t r;
    if(type!=1||!size||size>SECTOR-sizeof r) return false;
    uint32_t a=newest(true,&r)==PREF?PREF+SECTOR:PREF;
    return game_erase(a) && game_put(a+sizeof r,data,size) &&
           finish(a,r.seq+1,size,game_crc(0,data,size));
}
static void reset_writer(uint32_t active,record_t r,unsigned len) {
    source=active;
    generation=r.seq+1;
    bank=(active==STATE)?STATE+BANK:STATE;
    copied=written=pending=sum=0;
    prefix=len;
    failed=false;
}
void log_start(void) {
    record_t r;
    uint32_t active=newest(false,&r);
    reset_writer(active,r,0);
}
uint32_t log_open(void) {
    record_t r;
    uint32_t active=newest(false,&r);
    if(!active||r.bytes<32) return 0;
    reset_writer(active,r,r.bytes-32);
    return r.bytes;
}
bool log_read(unsigned off,void *p,unsigned n) {
    return source && n<=LIMIT && off<=LIMIT-n && game_get(source+SECTOR+off,p,n);
}
static bool flush_page(void) {
    if(failed || !pending || written>LIMIT-pending) return false;
    if(written==0 && !game_erase(bank)) return false;
    uint32_t a=bank+SECTOR+written;
    if(!game_erase(a)||!game_put(a,page,pending)) return false;
    sum=game_crc(sum,page,pending);
    written+=pending;
    pending=0;
    return true;
}
bool log_push(const void *p,unsigned n) {
    if(failed || n>SECTOR) return false;
    while(copied<prefix) {
        pending=prefix-copied;
        if(pending>SECTOR) pending=SECTOR;
        if(!log_read(copied,page,pending)) goto error;
        copied+=pending;
        if(pending==SECTOR && !flush_page()) goto error;
    }
    while(n) {
        unsigned take=n<SECTOR-pending?n:SECTOR-pending;
        memcpy(page+pending,p,take);
        pending+=take;
        n-=take;
        p=(const uint8_t*)p+take;
        if(pending==SECTOR && !flush_page()) goto error;
    }
    return true;
error:
    failed=true;
    return false;
}
bool log_commit(const void *footer) {
    if(!log_push(footer,32)||(pending&&!flush_page())||
       !finish(bank,generation,written,sum)) { failed=true; return false; }
    return log_open()!=0;
}
