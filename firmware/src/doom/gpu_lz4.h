#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

/* Raw LZ4 blocks have no dictionary across the 1 KiB boundary. A match
 * can reference earlier bytes in the same match, so copy forward. */
static bool gpu_unpack(uint8_t *dst, unsigned size, const uint8_t *src, unsigned len)
{
    unsigned i=0, p=0;
    while (i<len) {
        unsigned token=src[i++], n=token>>4;
        if (n==15) {
            do {
                if (i==len) return false;
                n+=src[i++];
            } while (src[i-1]==255);
        }
        if (n>len-i || n>size-p) return false;
        memcpy(dst+p,src+i,n);
        p+=n;
        i+=n;
        if (i==len) return p==size;
        if (len-i<2) return false;
        unsigned back=src[i]+256u*src[i+1];
        i+=2;
        if (!back || back>p) return false;
        n=token&15;
        if (n==15) {
            do {
                if (i==len) return false;
                n+=src[i++];
            } while (src[i-1]==255);
        }
        n+=4;
        if (n>size-p) return false;
        while (n--) { dst[p]=dst[p-back]; p++; }
    }
    return false;
}
