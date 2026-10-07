/* Minimal FreeRTOS shim: types and the tick rate the UI code assumes. */
#pragma once

#include <stddef.h>
#include <stdint.h>

typedef int BaseType_t;
typedef unsigned int UBaseType_t;
typedef uint32_t TickType_t;

#define pdPASS 1
#define pdFAIL 0
#define pdTRUE 1
#define pdFALSE 0

/* The board ticks at 100 Hz (CONFIG_FREERTOS_HZ=100), so there pdMS_TO_TICKS(16)
   truncates to a single 10 ms tick: the UI's own sleep can never be finer than
   10 ms and a 60 Hz refresh is out of reach. The host has a 1 ms scheduler
   (sim_main.c calls timeBeginPeriod(1)), so the shim ticks at 1 kHz and
   pdMS_TO_TICKS() is exact, which is what lets the simulator hold 60 fps.
   Code that reads a tick count as "10 ms per tick" is not affected here: the
   only such call sites live in media.c/video.c, which the host replaces with
   host_media.c. */
#define configTICK_RATE_HZ 1000
#define portTICK_PERIOD_MS (1000 / configTICK_RATE_HZ)

#define pdMS_TO_TICKS(ms) ((TickType_t)(((uint64_t)(ms) * (uint64_t)configTICK_RATE_HZ) / 1000u))
