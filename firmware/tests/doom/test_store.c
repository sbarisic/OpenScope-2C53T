/* Disposable memory only. Inject a torn operation at every metadata step. */
#include "store.h"
#include "store_host.h"
#include "packed_game.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

uint8_t doom_framebuffer[64000];
static uint8_t chip[1<<24], before[1<<24], expected[1<<24], wad[STATE-GAME];
static int ops, cut;
int flash_fs_raw_read_bytes(uint32_t a,void *p,unsigned n) {
    assert(a<=sizeof chip && n<=sizeof chip-a);
    memcpy(p,chip+a,n);
    return 0;
}
int flash_fs_raw_sector_erase(uint32_t a) {
    assert(game_write_allowed(a,SECTOR));
    assert(!(a%SECTOR));
    assert(a>=VOLUME && a<END_GAME);
    ++ops;
    memset(chip+a,255,ops==cut?SECTOR/2:SECTOR);
    return ops==cut;
}
int flash_fs_raw_program(uint32_t a,const void *p,unsigned n) {
    assert(game_write_allowed(a,n));
    assert(a>=VOLUME && a+n<=END_GAME);
    ++ops;
    if(ops==cut) n/=2;
    for(unsigned i=0;i<n;i++) {
        assert((chip[a+i]&((const uint8_t*)p)[i])==((const uint8_t*)p)[i]);
        chip[a+i]&=((const uint8_t*)p)[i];
    }
    return ops==cut;
}
static void check_unrelated(void) {
    for(unsigned a=0;a<sizeof chip;a+=SECTOR) {
        if(a==0x201000||a==0x203000||a==0x206000||(a>=GAME&&a<END_GAME)) continue;
        assert(!memcmp(before+a,chip+a,SECTOR));
    }
}
int main(int argc,char **argv) {
    assert(argc==3 || argc==4);
    FILE *f=fopen(argv[1],"rb");
    assert(f && fread(before,1,sizeof before,f)==sizeof before);
    fclose(f);
    f=fopen(argv[2],"rb");
    assert(f);
    unsigned n=fread(wad,1,sizeof wad,f);
    assert(n>0 && feof(f));
    fclose(f);
    uint8_t *p=doom_framebuffer;
    uint32_t meta=game_crc(0,before+0x203000,4096);
    meta=game_crc(meta,before+0x201000,4096);
    meta=game_crc(meta,before+0x206000,4096);
    memcpy(chip,before,sizeof chip);
    chip[GAME]=0;
    assert(!game_allocate(p)&&!ops);
    memcpy(chip,before,sizeof chip);
    chip[0x201000+500]^=1;
    assert(!game_allocate(p)&&!ops);
    memcpy(chip,before,sizeof chip);
    assert(game_allocate(p));
    check_unrelated();
    int steps=ops;
    memcpy(expected,chip,sizeof chip);
    for(cut=1;cut<=steps;cut++) {
        memcpy(chip,before,sizeof chip);
        ops=0;
        assert(!game_allocate(p));
        if(cut>4 && cut<steps) {
            assert(!game_repair(p,meta^1));
            assert(game_repair(p,meta));
            assert(!memcmp(chip,expected,sizeof chip));
        } else if(cut<=4) assert(!memcmp(chip,before,GAME));
        else assert(game_mount());
        check_unrelated();
    }
    cut=0;
    memcpy(chip,expected,sizeof chip);
    assert(game_mount());
    assert(!game_erase(0x201000)&&!game_erase(0xd00000)&&!game_erase(0xffe000));
    assert(!game_begin(STATE-GAME+1,0));
    uint32_t crc=game_crc(0,wad,n);
    assert(game_begin(n,crc));
    assert(!game_chunk(0,wad,4096,game_crc(0,wad,4096)^1));
    for(unsigned i=0;i<n;i+=SECTOR) {
        unsigned len=n-i>SECTOR?SECTOR:n-i;
        assert(game_chunk(i,wad+i,len,game_crc(0,wad+i,len)));
        assert(!game_chunk(i,wad+i,len,game_crc(0,wad+i,len)));
        if(i==0) assert(!game_commit());
    }
    game_file_t info;
    assert(game_commit()&&game_check(&info,p)&&info.size==n&&info.crc==crc);
    assert(!game_begin(n,crc)&&!memcmp(wad,chip+GAME,n));
    uint32_t prefs=42,read=0;
    assert(game_save_record(1,&prefs,4));
    assert(game_load_record(1,&read,4)&&read==prefs);
    if(argc==4) {
        static uint8_t packed[STATE-GAME];
        FILE *g=fopen(argv[3],"rb");
        assert(g);
        unsigned m=fread(packed,1,sizeof packed,g);
        assert(feof(g) && m>SECTOR);
        fclose(g);
        uint32_t sum=game_crc(0,packed,m);
        assert(!game_replace(crc^1,m,sum));
        assert(!game_replace(crc,STATE-GAME+1,sum));
        memcpy(expected,chip,sizeof chip);
        // Interrupt invalidation, erase, data, and publication in isolation.
        // A torn final manifest must remain invisible, even after a reboot.
        for(unsigned fault=1;fault<=4;fault++) {
            memcpy(chip,expected,sizeof chip);
            ops=0;
            cut=fault<4?fault:2+2*((m+4095)/4096);
            bool ok=game_replace(crc,m,sum);
            for(unsigned off=0;ok && off<m;off+=SECTOR) {
                unsigned len=m-off<SECTOR?m-off:SECTOR;
                ok=game_chunk(off,packed+off,len,game_crc(0,packed+off,len));
            }
            assert((!ok || !game_commit()) && game_mount() && !game_check(&info,p));
            assert(!memcmp(expected+STATE,chip+STATE,0x85000));
        }
        cut=0;
        assert(game_replace(0,m,sum));
        for(unsigned off=0;off<m;off+=SECTOR) {
            unsigned len=m-off<SECTOR?m-off:SECTOR;
            assert(game_resume(off,len,game_crc(0,packed+off,len)));
        }
        assert(game_commit() && game_check(&info,p) && info.crc==sum);
        game_file_t logical;
        assert(packed_open(info,&logical) && logical.size==n && logical.crc==crc);
        game_identity(logical.crc);
        assert(game_load_record(1,&read,4) && read==prefs);
        for(unsigned i=0;i<n;i+=997) {
            unsigned len=n-i<513?n-i:513;
            assert(packed_read(i,p,len) && !memcmp(wad+i,p,len));
        }
        assert(!packed_read(n,p,1));
        chip[GAME+m-1]^=1;
        assert(!packed_open(info,&logical));
        assert(!memcmp(expected+0xc86000,chip+0xc86000,sizeof chip-0xc86000));
        memcpy(chip,expected,sizeof chip);
        assert(game_check(&info,p));
        puts("PASS interrupted replacement, resume, logical reads and identity");
    }
    log_start();
    assert(log_push(wad,8192/2)&&log_push(wad+4096,80));
    assert(log_commit(wad+4176));
    assert(log_open()==4208 && log_read(0,p,4208)&&!memcmp(p,wad,4208));
    memcpy(expected,chip,sizeof chip);
    for(int k=1;k<=6;k++) {
        memcpy(chip,expected,sizeof chip);
        ops=0;
        cut=k;
        assert(log_open()==4208);
        bool ok=log_push(wad+4176,8)&&log_commit(wad+4184);
        assert(!ok);
        assert(log_open()==4208);
        assert(log_read(0,p,4208)&&!memcmp(p,wad,4208));
    }
    cut=0;
    assert(log_push(wad+4176,8)&&log_commit(wad+4184));
    assert(log_open()==4216&&log_read(0,p,4216)&&!memcmp(p,wad,4216));
    /* A truncated payload or bad header must fall back to the older bank. */
    const uint32_t b=STATE+0x40000;
    chip[b+SECTOR+4215]^=1;
    assert(log_open()==4208);
    chip[b+SECTOR+4215]^=1;
    chip[b+20]^=1;
    assert(log_open()==4208);
    chip[b+20]^=1;
    /* Exercise modular generation order across UINT32_MAX. */
    for(unsigned i=0;i<2;i++) {
        unsigned a=i?b:STATE;
        uint32_t seq=i?0:UINT32_MAX;
        memcpy(chip+a+8,&seq,4);
        uint32_t check=game_crc(0,chip+a,20);
        memcpy(chip+a+20,&check,4);
    }
    assert(log_open()==4216);
    /* Fill the inactive bank, then overflow with the commit footer. */
    log_start();
    for(unsigned i=0;i<63;i++) assert(log_push(wad,SECTOR));
    assert(!log_commit(wad));
    assert(log_open()==4216);
    chip[GAME+8]^=1;
    assert(!game_check(&info,p));
    check_unrelated();
    printf("PASS %u bytes, %08x, %d metadata and 6 save interruptions\n",n,crc,steps);
}
