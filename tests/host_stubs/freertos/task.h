#pragma once
#include <stdint.h>
#include "FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

int xTaskCreate(void (*task)(void *), const char *name, unsigned stack,
                void *arg, unsigned priority, TaskHandle_t *handle);
int xTaskCreatePinnedToCore(void (*task)(void *), const char *name, unsigned stack,
                            void *arg, unsigned priority, TaskHandle_t *handle, int core);
TickType_t xTaskGetTickCount(void);
void vTaskDelay(TickType_t ticks);
int xTaskNotifyGive(TaskHandle_t handle);
uint32_t ulTaskNotifyTake(int clear_count, TickType_t ticks);
void vTaskDelete(TaskHandle_t handle);
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t handle);

#ifdef __cplusplus
}
#endif
