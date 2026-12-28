#pragma once
#include <stdint.h>
#include <string.h>
/* One ASCII-safe frame per line. CRC covers the full fixed-width prefix.
 * The zero-length request uses the opcode as the only argument. */
static inline uint32_t rs_line_crc(const char *p,unsigned n)
{
    uint32_t c=~0u;
    while(n--) {
        c^=(unsigned char)*p++;
        for(unsigned j=0;j<8;j++) c=(c>>1)^((0u-(c&1))&0xedb88320u);
    }
    return ~c;
}
static inline int rs_frame(const char *line,uint32_t session,uint32_t *id)
{
    if(strlen(line)!=30 || memcmp(line,"@3",2)) return -1;
    unsigned words[5]={0};
    for(unsigned i=2;i<30;i++) {
        unsigned c=line[i];
        if(c>='0' && c<='9') c-='0';
        else if(c>='a' && c<='f') c-='a'-10;
        else return -1;
        unsigned j=i<4?0:i<12?1:i<20?2:i<22?3:4;
        words[j]=(words[j]<<4)+c;
    }
    if(!words[1] || words[3] || words[4]!=rs_line_crc(line,22)) return -1;
    *id=words[1];
    if(words[2]!=session && (words[0] || words[2])) return -2;
    return words[0]<=14?(int)words[0]:-3;
}
