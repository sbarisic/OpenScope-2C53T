#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "race.h"
#include "quality.h"
extern race game;
#include "voxel.h"
#ifdef GPU_RALLY
#include "city.h"
typedef city secondary;
#else
typedef island secondary;
#endif
secondary *world(void);

enum path { CPU, DMA1_LCD, DMA2_LCD, RAM_CHECK, DIRECT, BUFFERED, BASELINE, CUBE_CHECK, CUBE, SERIALIZED, RACE_CHECK, RACE, ISLAND_CHECK, ISLAND, ISLAND_FAST, RACE_192, RACE_120, PATHS };
static inline bool scaled_race(unsigned path)
{
    return path==RACE_192 || path==RACE_120;
}
static inline bool is_race(unsigned path)
{
    return path==RACE || path==RACE_CHECK || scaled_race(path);
}
// Keep the HUD, course selector and results native. Only reduce the
// scene vertically. Every transfer already returns all 320 columns.
static inline unsigned race_rows(unsigned path,unsigned mode,unsigned y)
{
    if (mode!=RACING || y<24 || y>=212) return 1;
    return path==RACE_120?2:1+(path==RACE_192 && y%5==2);
}
extern const char *const paths[PATHS];
enum { SAMPLES=4096 };
#define HZ (system_core_clock)
#define US (system_core_clock/1000000u)
struct result {
    governor budget;
    unsigned active_peak,scene_peak,retries,uploads,upload_us,over_budget,late;
    unsigned second_frames,min_fps,worst_frame,worst_at,worst_row,worst_scene,last_row,last_scene;
    uint16_t timing[512]; // 100 us bins, last saturates at 51.1 ms
    unsigned commands,peak,primitives,scene_us,encode_us,cast_us,packets;
    unsigned hz, path, br, pattern, frames, error, aborted, stalls;
    unsigned work, checksum, start, worst, setup, mismatch;
    uint64_t cycles;
    uint32_t durations[SAMPLES];
};
#ifdef GPU_INDEX_TEST
extern bool index_enabled;
extern unsigned index_short,index_packed,index_cycles;
#endif
extern struct result run;
extern bool snapshot;
unsigned configure(void);
bool draw(unsigned count);
#define UPDATE_LIMIT (120u*1024u)
uint8_t *update_buffer(void);
void release_bus(void);
bool begin_bus(void);
