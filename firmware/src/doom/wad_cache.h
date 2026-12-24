#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// The game partition is immutable while SPI2 fast reads are enabled.
// Each two-way set records the next victim. Use address AND byte count
// as the tag. A cached short column cannot satisfy a longer request.
typedef struct {
    uint32_t tags[33][2];
    uint8_t small[48][16];
    uint8_t medium[2][96];
    uint8_t large[16][128];
    uint8_t victim[33];
} wad_cache_t;
_Static_assert(sizeof(wad_cache_t)<=3392,"SPI2 cache exceeded original budget");

// Caller has checked 1..128 bytes and a 24-bit address. Multiply-high
// distributes the regular strides of a patch across 24 small sets.
static inline unsigned wad_set(uint32_t address,unsigned length)
{
    uint32_t key=address*0x9e3779b9u;
    if(length<=16) return (unsigned)(((uint64_t)key*24)>>32);
    if(length<=96) return 24;
    return 25+(key>>29);
}
static inline uint8_t *wad_data(wad_cache_t *cache,unsigned set,unsigned way)
{
    if(set<24) return cache->small[2*set+way];
    if(set==24) return cache->medium[way];
    return cache->large[2*(set-25)+way];
}
static inline bool wad_cached(wad_cache_t *cache,uint32_t address,void *dst,unsigned length)
{
    unsigned set=wad_set(address,length);
    uint32_t tag=address|(length<<24);
    unsigned way=cache->tags[set][0]!=tag;
    if(way && cache->tags[set][1]!=tag) return false;
    cache->victim[set]=way^1u;
    memcpy(dst,wad_data(cache,set,way),length);
    return true;
}
// A synchronous read or a fenced, successful DMA fill follows each
// miss. A failed transfer must never publish a partial column.
static inline void wad_fill(wad_cache_t *cache,uint32_t address,const void *src,unsigned length)
{
    unsigned set=wad_set(address,length);
    unsigned way=cache->victim[set];
    memcpy(wad_data(cache,set,way),src,length);
    cache->tags[set][way]=address|(length<<24);
    cache->victim[set]=way^1u;
}
