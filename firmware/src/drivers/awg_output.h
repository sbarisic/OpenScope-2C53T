#pragma once
#include "awg.h"
enum { AW_STOPPED, AW_ARMED, AW_PLAYING, AW_IDLE, AW_FAULT };
typedef struct {
    volatile uint32_t ignored, restarts, queued, missed, worst, starts, faults;
    volatile uint8_t state, step, pending, edge;
    volatile uint16_t idle;
} aw_status;
extern aw_status aw_live;
extern aw_program *volatile aw_active;
extern aw_program *volatile aw_draft;
bool aw_busy(void);
const char *aw_play(void);
const char *aw_apply(void);
void aw_stop(void);
void aw_service(void);
void aw_fire(void);
bool aw_edge_irq(void);
bool aw_fpga_arm(const aw_program *p);
bool aw_fpga_poll(void);
bool aw_fpga_release(void);
bool aw_library_busy(void);
