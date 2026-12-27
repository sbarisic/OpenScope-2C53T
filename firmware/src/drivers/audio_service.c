/* One bounded mailbox. Only the continuity task programs PB9/TMR11.
 * Step the short pitch envelopes at its existing cadence, avoiding a
 * sample-rate ISR and preserving the contact detector's polling rate. */
#include "audio_service.h"
#include "buzzer_pwm.h"
#include "settings_store.h"
#ifndef AUDIO_HOST
#include "FreeRTOS.h"
#include "task.h"
#else
#define taskENTER_CRITICAL()
#define taskEXIT_CRITICAL()
#endif
const char *const cue_names[FX_COUNT] = {
    "Key click","Confirm","Back","Function","Hold","Start","Stop","Warning"
};
typedef struct { uint16_t start, end, ms; } cue_t;
static const cue_t cues[FX_COUNT] = {
    {2200,1400,15}, {1700,2700,70}, {2400,1500,65}, {1100,2700,70},
    {2800,2800,60}, {900,2200,110}, {2500,1000,105}, {3100,1600,180}
};
static cue_t current;
static uint32_t started;
static unsigned level;
static bool pending, usb, closed;

void audio_cue(unsigned id, bool preview)
{
    if (id >= FX_COUNT) return;
    taskENTER_CRITICAL();
    if (!closed && !usb && instrument_options.volume &&
        (preview || (instrument_options.effects & (1u << id)))) {
        current = cues[id];
        level = 8 * instrument_options.volume;
        pending = true;
    }
    taskEXIT_CRITICAL();
}

void audio_usb(unsigned hz, unsigned duty, uint32_t ms)
{
    taskENTER_CRITICAL();
    if (!closed) {
        current = (cue_t){hz, hz, ms > 60000 ? 60000 : ms};
        level = duty;
        pending = usb = ms != 0;
    }
    taskEXIT_CRITICAL();
}

void audio_cancel(void)
{
    taskENTER_CRITICAL();
    if (!usb) current.ms = 0;
    taskEXIT_CRITICAL();
}

void audio_close(void)
{
    taskENTER_CRITICAL();
    closed = true;
    taskEXIT_CRITICAL();
}

void audio_service(uint32_t now, bool contact, unsigned hz, unsigned duty, bool stream)
{
    static unsigned old_hz, old_duty;
    taskENTER_CRITICAL();
    if (pending) started = now;
    pending = false;
    uint32_t dt = now - started;
    if (contact || stream || closed || dt >= current.ms) {
        current.ms = 0;
        usb = false;
    }
    if (closed || (!contact && !current.ms)) {
        hz = duty = 0;
    } else if (!contact) {
        hz = current.start + ((int)current.end - current.start) * (int)dt / current.ms;
        duty = level;
    }
    taskEXIT_CRITICAL();
    if (hz == old_hz && duty == old_duty) return;
    if (hz && duty) buzzer_pwm_set(hz, duty);
    else buzzer_pwm_off();
    old_hz = hz;
    old_duty = duty;
}
