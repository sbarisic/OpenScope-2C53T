#pragma once
#include "store.h"

bool link_decode(const uint8_t *in,unsigned bytes,uint8_t *dst,unsigned n);
bool packed_open(game_file_t file,game_file_t *logical);
bool packed_read(unsigned offset,void *dst,unsigned n);
bool packed_active(void);
bool packed_direct(unsigned address);
void packed_flat(unsigned at);
unsigned packed_forward(const uint8_t *data,unsigned n,uint8_t *encoded);
