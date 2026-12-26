#pragma once
#include <stdint.h>
#include <stdbool.h>

#define PAIR_DESCRIPTOR 512u
#define PAIR_MAGIC 0x31524453u /* SDR1 */
enum { APP_INSTRUMENT=1, APP_RADIO=2 };
typedef struct {
    uint32_t magic,board,abi,kind,fpga;
    char build[24];
} app_tag;
static inline bool app_valid(const app_tag *d,uint32_t sp,uint32_t pc,uint32_t len)
{
    return d->magic==PAIR_MAGIC && d->board==0x2c53 && d->abi==1 &&
        ((d->kind==APP_INSTRUMENT && d->fpga==0xd201) ||
         (d->kind==APP_RADIO && d->fpga==0x5101)) && d->build[0] &&
        sp>0x20000000 && sp<=0x20038000 && !(sp&7) &&
        len>=8192 && len<=757760 && !(len&1) &&
        (pc&1) && pc>=0x08007000+PAIR_DESCRIPTOR+sizeof(*d) && pc<0x08007000+len;
}
bool app_switch(void); /* returns only on refusal */
