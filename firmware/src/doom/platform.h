#pragma once
#include <stdbool.h>
#include <stdint.h>
unsigned game_time(void);
void game_start(void);
void game_service(void);
void game_fail(const char *msg) __attribute__((noreturn));
void game_cache_guard(uint32_t address, uint32_t length);
uint16_t game_buttons(bool in_menu);
void game_video(void);
void game_frame(void);
bool game_benchmark(bool low);
bool game_idle(void);
bool game_benchmark_run(bool low,unsigned music,unsigned sfx,unsigned route);
void game_lost_time(unsigned ms);
void game_sample_frame(uint32_t now);
void game_report(char *msg,unsigned len);
void game_mix_report(char *msg,unsigned len);
void game_input(void);
void game_shell(void);
void game_reset_clock(void);
void game_action(unsigned id);
void game_new(void);
void game_record(void);
void game_options(void);
extern bool low_detail;
extern uint8_t game_move_phase;
extern uint32_t frames, ticks, underruns, worst_ms;
void game_prefs(bool load);
void game_double(uint8_t *p);
void game_audio(uint32_t samples);
