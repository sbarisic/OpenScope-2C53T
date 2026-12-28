#pragma once
#include "battery_runtime.h"
void rs_filter(battery_filter_t *,battery_window_t *,unsigned,unsigned);
battery_runtime_t rs_runtime(battery_trend_t *,const battery_info_t *,unsigned,unsigned);
void rs_bind(void);
int rs_common(const char *);
const uint8_t *rs_unpack(void *,const uint8_t *,unsigned,unsigned);
