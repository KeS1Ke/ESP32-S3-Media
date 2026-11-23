#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned TickType_t;
typedef struct HostMutex *SemaphoreHandle_t;
typedef void *TaskHandle_t;
typedef struct { int depth; } portMUX_TYPE;
#define portMAX_DELAY ((TickType_t)-1)
#define pdPASS 1
#define pdTRUE 1
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define portMUX_INITIALIZER_UNLOCKED {0}

void portENTER_CRITICAL(portMUX_TYPE *mux);
void portEXIT_CRITICAL(portMUX_TYPE *mux);

#ifdef __cplusplus
}
#endif
