#ifndef MEASURE_STATS_H
#define MEASURE_STATS_H
#include <stdint.h>
typedef struct {
    uint32_t levels[2], timing[2], delayed, dropped, voltage_us, timing_us;
    uint32_t reports, accepted, lost, last_rx, age_ms, worst_ms, painted;
    uint32_t latency[6];
} measure_stats_t;
extern volatile measure_stats_t measure_stats;
#endif
