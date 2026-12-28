#pragma once
#include <stdint.h>
static unsigned image_crc(const uint8_t *src,unsigned n)
{
    unsigned v=~0u;
    while (n--) {
        v^=*src++;
        for (int j=0;j<8;j++) v=(v>>1)^((v&1)?0xedb88320u:0);
    }
    return ~v;
}
