#pragma once
#include <stdint.h>
#include <stdbool.h>

enum { AW_STEPS=8, AW_CUSTOM=8, AW_SHAPES=3, AW_POINTS=32 };
enum { AW_CONT, AW_SINGLE, AW_BURST, AW_SEQUENCE };
enum { AW_MANUAL, AW_DELAY, AW_EDGE, AW_PERIOD };
enum { AW_IGNORE, AW_RESTART, AW_QUEUE };
enum { AW_ZERO, AW_VALUE, AW_FIRST, AW_LAST };
enum { AW_RAMP, AW_HOLD, AW_STEP, AW_CURVE };
enum { AW_DUTY=1, AW_COARSE=2, AW_DETAIL=4, AW_FAST=8 };

typedef struct {
    uint16_t x, y;
    uint8_t kind;
    int8_t bend;
} aw_point;
typedef struct { aw_point p[AW_POINTS]; uint8_t n; } aw_shape;
typedef struct {
    uint32_t mhz, length, delay_ms; /* millihertz, cycles or milliseconds */
    uint16_t vpp, mid, phase;       /* millivolts and degrees */
    uint8_t wave, duty, timed;
    /* Derived on every validation, never trusted on load. */
    uint8_t warnings;
    uint16_t low, span;
    uint32_t inc, rem, threshold;
} aw_step;
typedef struct {
    aw_step step[AW_STEPS];
    aw_shape shape[AW_SHAPES];
    uint32_t interval_ms;
    uint16_t idle_mv;
    uint8_t count, mode, repeat, source, policy, idle, channel, falling, level, rate;
} aw_program;
typedef struct {
    uint64_t left, delay;
    uint32_t phase, error, rng, denominator;
    uint16_t idle;
    uint8_t index, done, infinite, timed;
} aw_cursor;
_Static_assert(sizeof(aw_step)<=40 && sizeof(aw_program)<=1024,"GEN bank overflow");
void aw_default(aw_program *p);
uint32_t aw_rate(const aw_program *p);
const char *aw_compile(aw_program *p, unsigned *bad);
const char *aw_validate(aw_program *p, unsigned *bad);
uint16_t aw_code(const aw_program *p,unsigned step,uint32_t phase,uint32_t noise);
void aw_begin(const aw_program *p,aw_cursor *c);
void aw_fill(const aw_program *p,aw_cursor *c,uint16_t *out,unsigned n);
unsigned aw_table(const aw_program *p);
int aw_custom(aw_program *p,unsigned index);
void aw_remove(aw_program *p,unsigned index);
