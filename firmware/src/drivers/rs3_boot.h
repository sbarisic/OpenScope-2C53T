#pragma once
#include "resident.h"
#include "power.h"
#define RS3_COOKIE 0x33424900u
#define RS3_TOKEN ((volatile uint32_t *)0x20037fc0u)
#define RS3_STATE ((volatile rs3_state *)0x20037dc0u)
typedef struct {
    uint32_t request,trial,generation,challenge,answer,cause,power,after;
    uint32_t history_crc,origin;
    uint32_t battery[118];
} rs3_state;
_Static_assert(sizeof(rs3_state)==512,"retained memory");
void rs3_start(unsigned cause,power_boot_t power) __attribute__((noreturn));
void rs3_battery_save(void);
void rs3_battery_restore(void);
