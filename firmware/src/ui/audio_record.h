#pragma once
#include "audio_service.h"
#include "menu_prefs.h"
#include "meter_interlock.h"
#include "battery.h"
#include <string.h>
#include <math.h>

/* Internal 2 KiB startup page. Preserve OSC2 words 0..3, optional quality
 * marker 4..5. Append audio records to avoid erasing on each adjustment.
 * Only compact a page whose entire non-erased content is recognized. */
#define AUDIO_V1 0x31445541u
typedef struct {
    uint32_t version;
    audio_config_t data;
    uint32_t check;
} audio_record_t;
enum { AUDIO_WORDS=sizeof(audio_record_t)/4 };
_Static_assert(sizeof(audio_record_t)==52,"change the audio record version");
static inline uint32_t audio_checksum(const audio_record_t *r)
{
    const unsigned char *p=(const unsigned char *)r;
    uint32_t hash=2166136261u;
    for (unsigned i=0;i<sizeof(*r)-4;i++) hash=(hash^p[i])*16777619u;
    return hash & 0x7fffffffu; /* an erased last word cannot commit */
}
static inline bool audio_valid(const audio_config_t *c)
{
    if (c->contact>10 || c->alerts>10 || c->ui>10 || c->reserved ||
        (c->enabled>>FX_COUNT)) return false;
    for (unsigned i=0;i<3;i++) {
        const monitor_config_t *m=&c->mode[i];
        if (m->features>15 || m->repeat>3 || m->sensitivity>4 ||
            m->span>(i==2?6:3) || !isfinite(m->low) || !isfinite(m->high) ||
            m->low<(i?0:-1000) || m->high>(i==2?100000000:1000) ||
            m->low>=m->high) return false;
    }
    return true;
}
/* Returns next free word, or zero to inhibit writes on foreign or torn
 * data. A prior verified record is still usable in the latter case. */
#define GUARD_V1 0x314C5647u
/* A tag, packed DC/AC limits and commit check. Older firmware stops
 * before an unknown tag and refuses to erase the unrecognized tail. */
static inline uint32_t guard_check(uint32_t limits)
{
    return (GUARD_V1 ^ limits ^ 0x56A98BF2u) & 0x7fffffffu;
}
#define GUARD_V2 0x324C5647u
static inline uint32_t guard_v2_check(uint32_t value)
{
    /* Fold in every bit, including the enable flag. Erased check words
     * can never validate, even for an interrupted append. */
    uint32_t crc=GUARD_V2 ^ value;
    for(unsigned j=0;j<32;j++) crc=(crc>>1)^(0xedb88320u & (0u-(crc&1)));
    return crc&0x7fffffffu;
}
/* BAT1 uses a separate append so marking full cannot change the interlock
 * or audio. A zero value explicitly restores the stock bands. */
#define BATTERY_V1 0x31544142u
static inline uint32_t battery_commit(uint16_t mv)
{
    return mv | ((uint32_t)(uint16_t)~mv << 16);
}
static inline unsigned pref_decode_page(uint32_t *menus,bool *enabled,const volatile uint32_t *p,unsigned words,
                                       audio_config_t *out,guard_limits_t *limits,uint16_t *full)
{
    unsigned i=6;
    while (i<words && p[i]!=UINT32_MAX) {
        unsigned id=p[i]-MENU_V1;
        if (id<PREF_COUNT && i+3<=words) {
            uint32_t v=p[i+1];
            if (!menu_valid(id,v) || p[i+2]!=menu_check(id,v)) return 0;
            if (menus) menus[id]=v;
            i+=3;
            continue;
        }
        if (p[i]==BATTERY_V1 && i+2<=words) {
            uint16_t mv=(uint16_t)p[i+1];
            if (p[i+1]!=battery_commit(mv) || (mv && !battery_full_valid(mv))) return 0;
            if (full) *full=mv;
            i+=2;
            continue;
        }
        if ((p[i]==GUARD_V1 || p[i]==GUARD_V2) && i+3<=words) {
            uint32_t w=p[i+1];
            bool v2=p[i]==GUARD_V2;
            if (p[i+2]!=(v2 ? guard_v2_check(w) : guard_check(w))) return 0;
            if (enabled) *enabled=v2 && (w>>31);
            if (v2) w&=0x7fffffffu;
            guard_limits_t l={(uint16_t)w,(uint16_t)(w>>16)};
            if (!gi_limits_ok(l)) return 0;
            if (limits) *limits=l;
            i+=3;
            continue;
        }
        if (p[i]!=AUDIO_V1 || i+AUDIO_WORDS>words) return 0;
        audio_record_t r;
        for (unsigned j=0;j<AUDIO_WORDS;j++) {
            uint32_t w=p[i+j];
            memcpy((char *)&r+4*j,&w,4);
        }
        if (r.check!=audio_checksum(&r) || !audio_valid(&r.data)) return 0;
        if (out) *out=r.data;
        i+=AUDIO_WORDS;
    }
    for (unsigned j=i;j<words;j++) if (p[j]!=UINT32_MAX) return 0;
    return i;
}
static inline unsigned pref_decode_all(bool *enabled,const volatile uint32_t *p,unsigned words,
                                       audio_config_t *out,guard_limits_t *limits,uint16_t *full)
{
    return pref_decode_page(NULL,enabled,p,words,out,limits,full);
}
static inline unsigned pref_decode(bool *enabled,const volatile uint32_t *p,unsigned words,audio_config_t *out,guard_limits_t *limits)
{
    return pref_decode_all(enabled,p,words,out,limits,NULL);
}
static inline unsigned pref_scan(const volatile uint32_t *p,unsigned words,audio_config_t *out,guard_limits_t *limits)
{
    return pref_decode(NULL,p,words,out,limits);
}
static inline unsigned audio_scan(const volatile uint32_t *p,unsigned words,audio_config_t *out)
{
    return pref_scan(p,words,out,NULL);
}
