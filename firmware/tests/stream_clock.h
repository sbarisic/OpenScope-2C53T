#pragma once
#include <stdint.h>
typedef uint32_t TickType_t;
extern uint32_t ticks;
#define xTaskGetTickCount() ticks
#define xTaskGetTickCountFromISR() ticks
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
#define vTaskDelay(n) (ticks += (n))
#define ulTaskNotifyTake(clear, n) vTaskDelay(n)
