#pragma once
#include "resident_map.h"
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    uint32_t magic,board,layout,id,abi,base,size,codec;
    char build[24];
    uint8_t reserved[60];
    uint32_t crc,check,commit;
} rs_header;
_Static_assert(sizeof(rs_header)==128,"RS2");
enum { RS_NORMAL,RS_USB,RS_RETURN,RS_RADIO_BOOT,RS_SERVICE,RS_TRIAL,RS_PASSED,RS_CAN,RS_CAN_RETURN };
void rs_dispatch(uint32_t cause);
void rs_reset(unsigned request);
unsigned rs_request(void);
bool rs_session_theme(void);
bool rs_can_write(void);
void rs_prepare(void);
void rs_park(void);
bool rs_testing(void);
void rs_health(bool ready);
bool rs_valid(unsigned id);
