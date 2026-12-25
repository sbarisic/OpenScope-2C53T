#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* Each tagged SPI transaction adds 256 simultaneous pairs. Only the
 * acquisition task mutates staging. A discontinuity requires a full
 * 1024 fresh samples before the next publication. */
enum { WF_HOP=256, WF_SAMPLES=1024, WF_BYTES=2*WF_HOP };
typedef struct {
    uint16_t next;
    uint8_t filled;
} wf_chain_t;

static inline bool wf_append(wf_chain_t *chain, uint16_t tag, const uint8_t *pairs,
                             uint8_t *ch1, uint8_t *ch2, int offset)
{
    if (tag!=chain->next) chain->filled=0;
    chain->next=(uint16_t)(tag+1u);
    if (chain->filled==WF_SAMPLES/WF_HOP) {
        memmove(ch1,ch1+WF_HOP,WF_SAMPLES-WF_HOP);
        memmove(ch2,ch2+WF_HOP,WF_SAMPLES-WF_HOP);
        --chain->filled;
    }
    unsigned at=chain->filled*WF_HOP;
    for (unsigned i=0;i<WF_HOP;i++) {
        int a=pairs[2*i]+offset, b=pairs[2*i+1]+offset;
        ch1[at+i]=a<0 ? 0 : a>255 ? 255 : a;
        ch2[at+i]=b<0 ? 0 : b>255 ? 255 : b;
    }
    return ++chain->filled==WF_SAMPLES/WF_HOP;
}
