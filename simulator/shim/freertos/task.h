/* Minimal FreeRTOS task shim: one Windows thread per xTaskCreate. */
#pragma once

#include "freertos/FreeRTOS.h"

typedef void (*TaskFunction_t)(void *);

BaseType_t xTaskCreate(TaskFunction_t task, const char *name, uint32_t stack_depth, void *arg,
                       UBaseType_t priority, void *created_handle);
void vTaskDelay(TickType_t ticks);
void vTaskDelete(void *handle);
TickType_t xTaskGetTickCount(void);
