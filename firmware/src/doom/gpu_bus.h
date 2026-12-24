#pragma once
#include <stdint.h>
#include <stdbool.h>
enum { IDENT=0xd0, TEXTURE, LIGHT, COLUMN, SPAN };
unsigned gpu_bus_init(void);
bool gpu_send(uint8_t op,unsigned slot,uint32_t pos,uint32_t step,const uint8_t *src,unsigned n);
const uint8_t *gpu_receive(void);
uint32_t gpu_cycles(void);
extern unsigned gpu_mhz,gpu_bytes,gpu_wait,gpu_error;
#ifdef DOOM_LINK
void gpu_request_slow(unsigned reason);
extern unsigned gpu_hwcrc;
extern unsigned gpu_rate,gpu_pairs,gpu_saved,gpu_polls,gpu_overlap,gpu_forwarded,gpu_fallback,gpu_measured,gpu_first_rate;
extern uint32_t gpu_fault_detail, gpu_first_fault;
const uint8_t *gpu_pair(uint8_t op,unsigned slot,uint32_t p,uint32_t step,
                        const uint8_t *src,unsigned n);
#endif
