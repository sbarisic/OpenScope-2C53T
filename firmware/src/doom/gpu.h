#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef DOOM_GPU
enum { GPU_WALL, GPU_FLAT, GPU_POST };
bool wad_accelerate(bool enable);
bool wad_enabled(void);
void wad_prefetch(void);
bool wad_finish_column(void);
void gpu_local_end(void);
extern unsigned wad_bytes,wad_cycles,wad_hits,wad_reads;
void gpu_boot(void);
#ifdef DOOM_LINK
bool gpu_test_slow(void);
#endif
void gpu_lcd_init(void);
bool gpu_present(const uint8_t *,const uint16_t *,unsigned);
void gpu_profile(unsigned section);
void gpu_profile_start(void);
void gpu_profile_stop(void);
void gpu_profile_report(char *,unsigned);
void gpu_sync(void);
void gpu_begin(void);
void gpu_plane(void);
const uint8_t *gpu_flat_copy(const uint8_t *src);
const uint8_t *gpu_light(const uint8_t *map);
void gpu_report(char *,unsigned);
void gpu_mode(unsigned);
bool gpu_draw(unsigned kind,uint8_t *dst,const uint8_t *source,const uint8_t *map,
              unsigned n,uint32_t pos,uint32_t step,unsigned available);
#else
#define gpu_profile(section) ((void)0)
#define gpu_sync() ((void)0)
#define gpu_begin() ((void)0)
#define gpu_boot() ((void)0)
#endif
