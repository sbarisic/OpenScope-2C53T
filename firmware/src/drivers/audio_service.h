#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    FX_CLICK, FX_ACCEPT, FX_BACK, FX_FUNCTION, FX_HOLD, FX_LIVE,
    FX_START, FX_STOP, FX_BATTERY, FX_OVERLOAD, FX_BREAK, FX_SPAN,
    FX_HIGH, FX_LOW, FX_PEAK, FX_CONTACT, FX_POS, FX_NEG, FX_FLOOR, FX_TOP,
    FX_COUNT, FX_INTERLOCK=FX_COUNT /* internal warning, no persisted bit */
} cue_t;
enum { PITCH=1, LOW_ALARM=2, HIGH_ALARM=4, PEAK_ALERT=8 };
typedef struct {
    float low, high;
    uint8_t features, span, repeat, sensitivity;
} monitor_config_t;
typedef struct {
    uint32_t enabled;
    uint8_t ui, alerts, contact, reserved;
    monitor_config_t mode[3];
} audio_config_t;
typedef struct {
    float peak, trip;
    uint32_t breaks;
    uint16_t hz;
    int8_t alarm;
    bool valid, above, negative;
} audio_status_t;
extern audio_config_t audio_config;
extern const char *const cue_names[FX_COUNT];
static inline bool audio_supported(unsigned m) { return m==0 || m==1 || m==6; }
static inline monitor_config_t *audio_mode(unsigned m)
{
    return &audio_config.mode[m==6 ? 2 : m==1];
}
float audio_span(unsigned m, unsigned index);
void audio_cue(cue_t id);
void audio_preview(int id);
void audio_cancel_preview(void);
void audio_usb(uint32_t hz, uint32_t ms, uint32_t duty);
void audio_shutdown(bool goodbye);
void audio_service(uint32_t now, bool contact, unsigned hz, unsigned duty);
void audio_context(bool meter, unsigned mode, bool monitoring, bool held, uint32_t now);
void audio_invalid(unsigned mode, bool overload);
void audio_report(unsigned mode, float raw, float filtered, float count, uint32_t received);
void audio_reset_peak(void);
void audio_reconfigure(void);
void audio_break(void);
audio_status_t audio_status(void);
unsigned audio_output_hz(void);
unsigned audio_clips(void);
