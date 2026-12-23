#pragma once
#include <stdint.h>
#include <stdbool.h>
enum { IDENT=0xd0, TEXTURE, LIGHT, COLUMN, SPAN };
unsigned gpu_bus_init(void);
bool gpu_send(uint8_t op,unsigned slot,uint32_t pos,uint32_t step,const uint8_t *src,unsigned n);
const uint8_t *gpu_receive(void);
uint32_t gpu_cycles(void);
extern unsigned gpu_mhz,gpu_bytes,gpu_wait,gpu_error;
