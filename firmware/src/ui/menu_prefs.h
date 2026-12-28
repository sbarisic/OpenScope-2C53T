#pragma once
#include <stdint.h>
#include <stdbool.h>

/* Independent append-only records on the existing OSC2 page.
 * 0xffffffff is never a valid value. No meter mode or output-enable bit. */
enum { PREF_SCOPE, PREF_RADIO,
#ifdef RS3
       PREF_BOOT, /* bit 0 startup mode, bit 1 display quality */
#endif
       PREF_COUNT };
#define MENU_V1 0x31554e4du
static inline uint32_t menu_check(unsigned id,uint32_t value)
{
    uint32_t crc=(MENU_V1+id)^value;
    for (unsigned j=0;j<32;j++) crc=(crc>>1)^(0xedb88320u & (0u-(crc&1)));
    return crc&0x7fffffffu;
}
static inline bool menu_valid(unsigned id,uint32_t v)
{
#ifdef RS3
    if (id==PREF_BOOT) return v<4;
#endif
    if (id==PREF_RADIO)
        return v<2048 && (v&15)<10 && ((v>>5)&3)<3 && (v>>7)<=10;
    return id==PREF_SCOPE && v<(1u<<19) && ((v>>2)&7)<6 && ((v>>5)&3)<3 &&
           ((v>>7)&7)<6 && ((v>>10)&3)<3 && ((v>>16)&3)<3;
}
bool menu_pref_save(unsigned id,uint32_t value);
uint32_t menu_pref_read(unsigned id);
