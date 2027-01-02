#pragma once
#include <stdint.h>

// 8 three-bit symbols arrive as 4 bytes, high nibble first.
// Each pair is compacted to six bits, then halfwords to twelve bits.
static inline uint32_t shrink(uint32_t v){
  uint32_t x=((v>>4)&0x07070707u)|((v&0x07070707u)<<3);
  uint32_t y=(x&0x003f003fu)|((x>>2)&0x0fc00fc0u);
  return (y&0xfffu)|((y>>4)&0xfff000u);
}
// Output has 3*words bytes rounded up to a whole writable word.
__attribute__((noinline,optimize("O3")))
static void pack3(const uint32_t *src,uint32_t *dst,int words){
  for(;words>=4;words-=4,src+=4,dst+=3){
    uint32_t a=shrink(src[0]),b=shrink(src[1]),c=shrink(src[2]),d=shrink(src[3]);
    dst[0]=a|(b<<24);
    dst[1]=(b>>8)|(c<<16);
    dst[2]=(c>>16)|(d<<8);
  }
  if(words){
    uint32_t a=shrink(src[0]);
    uint32_t b=words>=2?shrink(src[1]):0;
    uint32_t c=words>=3?shrink(src[2]):0;
    dst[0]=a|(b<<24);
    if(words>=2)dst[1]=(b>>8)|(c<<16);
    if(words>=3)dst[2]=c>>16;
  }
}

// A QIO halfword has its high bit tied low. Mask it anyway so even a
// corrupted word can never index past the table. Use two 12-bit lookups.
static void initTable(uint16_t *table){
  for(int i=0;i<32768;i++)table[i]=shrink(i);
}
static inline uint32_t expandPair(const uint16_t *table,uint32_t v){
  return table[v&0x7fff]|(uint32_t(table[(v>>16)&0x7fff])<<12);
}
__attribute__((noinline,optimize("O3")))
static void packFast(const uint32_t *src,uint32_t *dst,int words,const uint16_t *table){
  for(;words>=4;words-=4,src+=4,dst+=3){
    uint32_t a=expandPair(table,src[0]),b=expandPair(table,src[1]);
    uint32_t c=expandPair(table,src[2]),d=expandPair(table,src[3]);
    dst[0]=a|(b<<24);
    dst[1]=(b>>8)|(c<<16);
    dst[2]=(c>>16)|(d<<8);
  }
  if(words)pack3(src,dst,words);
}
