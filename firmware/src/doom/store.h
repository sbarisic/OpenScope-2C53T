#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { SECTOR = 4096, VOLUME = 0x200000, GAME = 0x340000, STATE = 0xc00000,
       JOURNAL = 0xc80000, END_GAME = 0xca0000 };
typedef struct { uint32_t size, crc; } game_file_t;
uint32_t game_crc(uint32_t crc, const void *buf, unsigned len);
bool game_mount(void);
bool game_allocate(uint8_t *work);
bool game_repair(uint8_t *work, uint32_t original);
bool game_begin(uint32_t length, uint32_t crc);
bool game_replace(uint32_t old_crc, uint32_t size, uint32_t crc);
bool game_resume(unsigned offset,unsigned n,uint32_t crc);
void game_identity(uint32_t crc);
bool game_chunk(uint32_t offset, const uint8_t *data, unsigned len, uint32_t crc);
bool game_commit(void);
bool game_check(game_file_t *out, uint8_t *scratch);
bool game_write_allowed(uint32_t addr, uint32_t len);
bool game_get(uint32_t address, void *data, unsigned len);
bool game_put(uint32_t address, const void *data, unsigned len);
bool game_erase(uint32_t address);
bool game_load_record(unsigned type, void *data, uint32_t size);
bool game_save_record(unsigned type, const void *data, uint32_t size);
void log_start(void);
uint32_t log_open(void);
bool log_read(unsigned off,void *p,unsigned n);
bool log_push(const void *p,unsigned n);
bool log_commit(const void *footer);
