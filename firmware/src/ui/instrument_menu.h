#ifndef INSTRUMENT_MENU_H
#define INSTRUMENT_MENU_H
#include "ui.h"

typedef enum {
    IM_CLOSED, IM_MODES, IM_RETURN, IM_ARROWS, IM_MEASURE, IM_TRIGGER,
    IM_VIEW, IM_CH1, IM_CH2, IM_WINDOW, IM_SPAN, IM_CURSOR, IM_MASK,
    IM_SWAP, IM_READOUT, IM_MODE, IM_EDGE, IM_LEVEL, IM_COUPLING, IM_PROBE, IM_ACQUIRE, IM_TOOLSET, IM_BATTERY,
    IM_BAT_SPAN, IM_BAT_POWER, IM_BAT_VIEW
} menu_id_t;

/* A choice menu stays inside Diagnostics, including during reduced-power operation. */
static inline bool menu_is_battery(unsigned child)
{
    return child==IM_BATTERY || child==IM_BAT_SPAN || child==IM_BAT_POWER || child==IM_BAT_VIEW;
}

enum { DEST_SCOPE, DEST_METER, DEST_GENERATOR, DEST_CAN, DEST_STREAM, DEST_SETTINGS, DEST_SDR, DEST_TOOLSET };
typedef struct { uint8_t root, child, row, sub; } menu_state_t;
menu_state_t menu_current(void);
#ifdef CH1_STREAM
void menu_reset_charged(void);
/* Formats the applied trigger and returns the one-based source channel. */
unsigned scope_trigger_value(char *out, unsigned n);
#endif

void menu_open(menu_id_t root);
void menu_cancel(void);
void menu_tools(unsigned channel);
void menu_modes(unsigned returning);
bool menu_key(button_id_t key);
bool menu_draw(void); /* display task, true when background needs restoring */
void menu_uncover(void);
int menu_checked(menu_id_t id, unsigned channel);
void menu_apply(menu_id_t id, unsigned item, unsigned channel);
#endif
