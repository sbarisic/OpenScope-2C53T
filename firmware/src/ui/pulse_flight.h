#ifndef PULSE_FLIGHT_H
#define PULSE_FLIGHT_H
#include "ui.h"

enum flight_status { READY, FLYING, PAUSED, CRASH };
typedef struct {
    int x, center;
    bool passed;
} gate_t;
typedef struct {
    enum flight_status state;
    uint32_t seed;
    unsigned score, phase;
    int y, velocity;
    gate_t gate[3];
    uint8_t tail[64];
} flight_t;

void flight_init(flight_t *f, uint32_t seed);
void flight_key(flight_t *f, button_id_t button);
void flight_advance(flight_t *f, unsigned ms);
void flight_row(const flight_t *f, int y, uint16_t *pixels);
#endif
