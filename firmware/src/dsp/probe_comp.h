#pragma once
#include <stdint.h>
/* 250 kS/s, 1 kHz, 50% duty. The drawing window starts 25 points
 * before a rising edge. Shape is measured across three complete cycles. */
enum { PROBE_RATE=12, PROBE_PERIOD=250, PROBE_POINTS=1024 };
typedef enum { PROBE_MISSING, PROBE_CLIP, PROBE_UNSTABLE, PROBE_LOW,
               PROBE_HIGH, PROBE_FLAT } probe_result_t;
typedef struct {
    int edge,low,high,error_bp; /* signed hundredths of one percent */
} probe_fit_t;
probe_result_t probe_measure(const uint8_t x[PROBE_POINTS],probe_fit_t *fit);
