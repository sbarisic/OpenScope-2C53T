#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef METER_LOG
/* Protocol version 1. Keep IDs in sync with Core/MeterProtocol.cs. */
enum { ML_VALUE, ML_FUNCTION, ML_HOLD, ML_RESUME, ML_OVERLOAD, ML_INVALID,
       ML_STALE, ML_CONTACT, ML_OPEN, ML_BREAK, ML_HISTORY_LOSS, ML_RX_LOSS,
       ML_THRESHOLD, ML_FAST, ML_SWITCHING, ML_UNCONFIRMED };
void instrument_command(const uint8_t *payload, unsigned len);
int instrument_take(bool blocked);
void meter_log_sync(void);
void meter_log_contact(bool closed, uint32_t tick);
void meter_log_publish(uint8_t kind, uint32_t tick, int32_t detail);
void meter_log_value(uint8_t mode, uint32_t tick, float value, int digits, const char *unit);
bool meter_log_input(bool blocked);
bool meter_log_active(void);
void meter_log_command(uint8_t cmd, const uint8_t *payload, unsigned len);
void meter_apply_function(uint8_t mode);
#endif
