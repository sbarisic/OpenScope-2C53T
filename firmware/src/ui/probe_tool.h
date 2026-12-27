#pragma once
#include "ui.h"
#include "probe_comp.h"

bool fpga_probe_setup(int channel);
const uint8_t *probe_trace(unsigned channel,uint32_t since,uint32_t now);
bool probe_active(void);
void probe_invalidate(void);
void probe_open(unsigned channel);
bool probe_close(void);
void probe_key(button_id_t key);
void probe_draw(uint32_t now);
