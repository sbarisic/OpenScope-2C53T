/* 2C53T matrix driver. Queue elements are key_event_t. */
#ifndef BUTTON_SCAN_H
#define BUTTON_SCAN_H

#include <stdbool.h>
#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "ui.h"  /* for button_id_t */

#include "keys.h"

void button_scan_init(QueueHandle_t button_queue);
void button_scan_start(void);
bool button_scan_inject(uint8_t id);
bool button_scan_recover(uint16_t *held);
bool button_scan_power_pair(void);
extern volatile uint32_t key_scans, key_max_cycles, key_losses;
#endif
