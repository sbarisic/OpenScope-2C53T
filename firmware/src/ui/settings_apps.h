#ifndef SETTINGS_APPS_H
#define SETTINGS_APPS_H
#include "ui.h"

void settings_app_open(int depth);
bool settings_app_active(void);
void settings_app_key(button_id_t key);
void settings_app_draw(uint32_t now, bool repaint);
bool settings_app_close_if_needed(void);
#endif
