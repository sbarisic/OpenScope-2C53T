#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// The transport owns its buffer only between FW_READY and cancel/apply.
// Commands are newline-delimited. No partial fields, signs or suffixes.
#define APP_BASE 0x08007000u
#include "bench.h"
static const char tag[] __attribute__((section(".app_pair"),used))="2C53T-GPU1-SRAM";
typedef struct { unsigned staged,received,expected_crc; } upload;
enum upload_reply { FW_REJECT, FW_CANCEL, FW_READY, FW_NEXT, FW_INSTALL };

#include "image_crc.h"

static bool parse_hex(const char *s,unsigned n,unsigned *out)
{
    unsigned v=0;
    for (unsigned i=0;i<n;i++) {
        unsigned c=s[i];
        if (c>='0' && c<='9') v=16*v+c-'0';
        else if (c>='a' && c<='f') v=16*v+c-'a'+10;
        else return false;
    }
    *out=v;
    return true;
}

static enum upload_reply transfer(upload *u,uint8_t *buf,const char *s)
{
    unsigned n=0,crc;
    if (!strcmp(s,"cancel")) {
        *u=(upload){0};
        return FW_CANCEL;
    }
    if (!strncmp(s,"begin ",6)) {
        s+=6;
        while (*s>='0' && *s<='9') {
            n=n*10+(*s++-'0');
            if (n>UPDATE_LIMIT) goto reject;
        }
        if (n<512 || (n&3) || *s!=' ' || strlen(s+1)!=8 || !parse_hex(s+1,8,&crc))
            goto reject;
        *u=(upload){n,0,crc};
        return FW_READY;
    }
    if (!u->staged) goto reject;
    if (*s=='+' && strlen(s)>7 && s[6]==' ' &&
        parse_hex(s+1,5,&n) && n==u->received) {
        s+=7;
        unsigned len=strlen(s);
        if (len>48 || (len&1) || len/2>u->staged-n) goto reject;
        for (unsigned i=0;i<len;i+=2) {
            unsigned v;
            if (!parse_hex(s+i,2,&v)) goto reject;
            buf[n++]=v;
        }
        u->received=n;
        return FW_NEXT;
    }
    if (u->received==u->staged && strlen(s)==19 && !memcmp(s,"apply GPU1 ",11) &&
        parse_hex(s+11,8,&crc) && crc==u->expected_crc && image_crc(buf,u->staged)==crc &&
        !memcmp(buf+388,tag,sizeof tag)) {
        uint32_t vectors[2];
        memcpy(vectors,buf,8);
        if (vectors[0]==0x20037fe0 && (vectors[1]&1) && vectors[1]>=APP_BASE+388+sizeof tag &&
            vectors[1]<APP_BASE+u->staged) return FW_INSTALL;
    }
reject:
    *u=(upload){0};
    return FW_REJECT;
}
