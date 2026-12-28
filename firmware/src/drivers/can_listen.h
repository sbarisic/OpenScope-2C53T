#ifndef OPEN_CAN_LISTEN_H
#define OPEN_CAN_LISTEN_H
#include "can_monitor.h"
#ifdef CAN_LISTEN
enum { CL_KEY_RESET = 0xfe, CL_KEY_EXIT = 0xff }; /* Hold MENU, consumed on the display task. */
enum { CL_OFF, CL_ENTER, CL_RUN, CL_STOPPED, CL_FAULT, CL_LEAVE, CL_CLEAR };
enum { CL_READY, CL_IMAGE, CL_INPUT, CL_DMA, CL_TIMEOUT, CL_MEMORY };
extern volatile uint8_t cl_state, cl_error;
extern cm_session *cl_session;
void cl_enter(void);
void cl_request(bool run, bool leave);
void cl_poll(void);
void cl_ready_irq(void);
bool spi3_receive_body(volatile uint8_t *dst, unsigned count);
void cl_ui_reset(void);
void cl_ui_invalidate(void);
void cl_key(unsigned key);
bool cl_queue_key(unsigned key);
extern volatile bool cl_display_hold, cl_display_busy;
bool cl_copy_bank(uint8_t *dst);
void cl_draw(void);
/* Preview a draft's Auto value without applying it to the front end. */
int cl_auto_threshold(cm_config draft);
unsigned cl_analog_start(cm_session *);
void cl_analog_stop(void);
#if defined(RS3_SCOPE) || defined(RS3_RADIO)
static inline bool cl_active(void) { return false; }
#else
static inline bool cl_active(void) { return cl_state!=CL_OFF; }
#endif
#else
static inline bool cl_active(void) { return false; }
#endif
#endif
