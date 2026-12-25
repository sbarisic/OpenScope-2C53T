/* Scope bar labels and openers. instrument_menu owns all popup state. */
#ifndef SCOPE_SOFTKEY_H
#define SCOPE_SOFTKEY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "softkey.h"

const softkey_bar_t *scope_softkey_bar(void);      /* the bar for the current view and menu */
bool                 scope_softkey_press(int8_t slot);
/* The bar's hold time ran out (scope_layout.h): close the menu and give the
 * arrows back to volts/div. Cursors keep them; they are on screen. */
void                 scope_softkeys_timeout(void);
void                 scope_softkeys_draw(void);
uint32_t             scope_softkeys_epoch(void);

const softkey_bar_t *const *scope_softkey_all_bars(void);
#endif
