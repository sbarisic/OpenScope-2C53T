#pragma once
#include "ui.h"
#include "audio_service.h"
enum { SOUND_MENU=9, SOUND_EFFECTS, SOUND_PREVIEW, INTERLOCK_MENU };
void sound_apply(int depth,unsigned row,unsigned value);
extern bool audio_dirty;
extern uint32_t audio_edited;
void save_audio(bool flush);
bool sound_key(button_id_t b);
void monitor_draw(unsigned m,const char *value,const char *unit,bool repaint);
void monitor_span(char *b,uint8_t n);
void monitor_edit(void);
bool monitor_editing(void);
void monitor_cancel(void);
bool monitor_key(button_id_t b);
