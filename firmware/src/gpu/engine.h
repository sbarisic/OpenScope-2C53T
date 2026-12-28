#pragma once
#include "race.h"

// Single producer on the game task, single consumer on the 8 kHz timer.
// Call reset only with the sample interrupt stopped.
// Single-shot cues share the ring with the racing engine. Build each
// while stopped. Playback ending at the last sample is intentional.
enum cue { NONE, HOP, CHISEL, BUILD, BEACON, COMPLETE_ISLE, SHOT };
void engine_cue(enum cue sound);
bool engine_finished(void);
void engine_reset(void);
void engine_fill(const race *r);
uint8_t engine_sample(void);
unsigned engine_underruns(void);
unsigned engine_clips(void);
unsigned engine_samples(void);
void arcade_pwm_start(void);
