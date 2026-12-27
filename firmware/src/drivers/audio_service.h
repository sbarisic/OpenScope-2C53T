#pragma once
#include <stdint.h>
#include <stdbool.h>

enum { FX_KEY, FX_ACCEPT, FX_CANCEL, FX_FUNCTION, FX_HOLD, FX_START, FX_STOP,
       FX_WARNING, FX_COUNT };
extern const char *const cue_names[FX_COUNT];
void audio_cue(unsigned effect, bool preview);
void audio_cancel(void);
void audio_close(void);
void audio_usb(unsigned hz, unsigned duty, uint32_t ms);
void audio_service(uint32_t now, bool contact, unsigned hz, unsigned duty, bool stream);
