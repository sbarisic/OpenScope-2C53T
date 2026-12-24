// Standalone guest fast-read cache. Optionally replay local address/length
// traces, without requiring game content or exposing it in test fixtures.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "wad_cache.h"

static wad_cache_t cache;
static unsigned hits, misses, bytes;

static void access_range(unsigned addr,unsigned n)
{
    assert(n>=1 && n<=128 && addr>=0x340000 && addr+n<=0xc00000);
    uint8_t expected[128], actual[130];
    memset(actual,0xa5,sizeof actual);
    for(unsigned i=0;i<n;i++)
        expected[i]=(uint8_t)((((addr+i)*2654435761u)>>24) ^ n);
    if(wad_cached(&cache,addr,actual+1,n)) {
        ++hits;
        bytes+=n;
    } else {
        ++misses;
        wad_fill(&cache,addr,expected,n);
        assert(wad_cached(&cache,addr,actual+1,n));
    }
    assert(actual[0]==0xa5 && actual[n+1]==0xa5);
    assert(memcmp(expected,actual+1,n)==0);
}

int main(int argc,char **argv)
{
    unsigned addr=0x340000;
    uint8_t dst[128];
    for(unsigned n=1;n<=128;n++) {
        assert(!wad_cached(&cache,addr,dst,n));
        access_range(addr,n);
        access_range(addr,n);
        access_range(0xc00000-n,n);
    }
    assert(hits==128);
    // The medium class has one set. Reusing the first entry must evict
    // the second on the next miss, including at the class boundaries.
    access_range(addr,17);
    access_range(addr+1,96);
    access_range(addr,17);
    access_range(addr+2,56);
    assert(!wad_cached(&cache,addr+1,dst,96));
    assert(wad_cached(&cache,addr,dst,17));
    unsigned seed=1;
    for(unsigned i=0;i<50000;i++) {
        seed=1664525u*seed+1013904223u;
        access_range(addr+(seed&0x7fff),(seed>>25)+1);
    }
    printf("PASS all lengths, collisions, exact tags and guards (%zu bytes)\n",sizeof cache);
    for(int file=1;file<argc;file++) {
        memset(&cache,0,sizeof cache);
        hits=misses=bytes=0;
        FILE *f=fopen(argv[file],"r");
        assert(f);
        int a;
        unsigned n;
        while(fscanf(f,"%d%u",&a,&n)==2)
            if(a>=0 && n && n<=128) access_range((unsigned)a,n);
        assert(feof(f) && !ferror(f));
        fclose(f);
        printf("%s %u hits %u misses %u bytes reused\n",argv[file],hits,misses,bytes);
    }
    return 0;
}
