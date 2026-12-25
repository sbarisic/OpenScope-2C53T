#pragma once
#include <stdint.h>
#include <stdbool.h>

#define STREAM_N 512u
#define STREAM_BYTES (STREAM_N + 33u)
enum { STR_CAPS = 0x30, STR_START, STR_STOP, STR_STATUS, STR_SHELL, STR_STATS,
       STR_CAPS_R = 0xa0, STR_STATE, STR_DATA, STR_SHELL_R, STR_STATS_R };
enum { STR_OFF, STR_WAIT, STR_LIVE, STR_ERROR };

typedef struct {
    uint8_t mode, range, ac;
    uint32_t session, drops, faults;
    uint8_t source, divisor;
} stream_view_t;

#define STREAM_CLOCK 12500000u
#define STREAM_MAX_CAPS 57
unsigned stream_caps(uint8_t *p, unsigned version, unsigned mode);
bool stream_active(void);
void stream_enter(void);
void stream_exit(void);
bool stream_exit_delayed(void);
stream_view_t stream_view(void);
void stream_request(uint8_t cmd, const uint8_t *p, uint16_t n);
void stream_poll(void);    /* FPGA task only */
void stream_usb_irq(void); /* after the vendor CDC handler */
bool stream_usb_online(void);
void stream_usb_stalled(void);
bool stream_usb_push(uint8_t *p, uint16_t n);
bool stream_hw_start(uint8_t range, uint8_t ac, bool pattern, uint8_t divisor, bool codec);
void stream_hw_stop(void);
uint16_t stream_hw_zero_q8(void);
bool stream_hw_ready(void);
bool stream_hw_read(uint16_t *tag, uint8_t *samples, uint16_t *stored, bool codec);
