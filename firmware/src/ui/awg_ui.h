#pragma once
#include "ui.h"
#include "awg_output.h"
bool aw_visible(void);
bool aw_key(button_id_t b);
void aw_leave(bool scope);
void aw_ui_tick(void);
void aw_draw(void);
void aw_invalidate(void);
void aw_draw_basic(const char *const labels[5],const char *const values[5],const char *hint);
void aw_hints(void);
uint32_t aw_epoch(void);
