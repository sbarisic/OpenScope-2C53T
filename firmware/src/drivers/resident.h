#pragma once
#if defined(RS3_ARCADE)
#include "rs3_arcade.h"
#elif defined(RS3)
#include "rs3_map.h"
#else
#include "resident_map.h"
#endif
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    uint32_t magic,board,layout,id,abi,base,size,codec;
    char build[24];
#if defined(RS3) || defined(RS3_ARCADE)
    uint32_t raw,wire_crc,first,second,api,features,need,iface;
    uint8_t reserved[28];
#else
    uint8_t reserved[60];
#endif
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
