#ifndef OPEN_CAN_RX_H
#define OPEN_CAN_RX_H
#include <stdbool.h>
#include <stdint.h>

enum { CR_EXT=1, CR_RTR=2, CR_FD=4, CR_BRS=8, CR_ESI=16, CR_ACK=32, CR_SWCAN=64 };
enum { CR_CRC, CR_STUFF, CR_FORM, CR_GAP, CR_ERRORS };
enum { CR_SW_NORMAL=3, CR_SW_FAST=5, CR_WAKE_BANK=8 };
enum { CR_RATES=10, CR_BANK=512, CR_HZ=12500000 };
/* ticks is the first dominant sample at SOF, relative to session start. */
typedef struct {
    uint64_t ticks;
    uint32_t id;
    uint8_t flags, dlc, len, epoch, data[64];
} cr_frame;
typedef void (*cr_receive)(void *, const cr_frame *);
typedef struct {
    cr_frame frame;
    uint32_t crc15, crc17, crc21, crc, value;
    int32_t next;
    uint16_t period, left;
    uint8_t field, repeated, prev, stuff, request, index, fixed, width, fast;
} cr_parser;
typedef struct {
    cr_receive receive;
    void *owner;
    uint64_t ticks, missed;
    uint32_t errors[CR_ERRORS], idle;
    uint16_t previous_tag, edges;
    uint8_t phase[CR_RATES];
    uint8_t manual, rate, data_rate, point, candidate, confidence, failures;
    uint8_t last, epoch, tagged, confirmed_fd, clipped;
    cr_frame pending;
    uint8_t prior_data;
    bool swcan, wake_high;
    uint32_t wakes;
    cr_parser parser[CR_RATES], alt[CR_RATES];
} cr_rx;

extern const uint32_t cr_baud[CR_RATES+1];
void cr_init(cr_rx *, unsigned rate, unsigned data_rate, unsigned point, cr_receive, void *);
void cr_gap(cr_rx *, uint32_t missing_banks);
void cr_feed(cr_rx *, const uint8_t *, unsigned len);
bool cr_bank(cr_rx *, const uint8_t packet[520]);
#endif
