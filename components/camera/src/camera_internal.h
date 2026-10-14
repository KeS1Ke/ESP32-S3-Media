#pragma once

#include <stddef.h>
#include <stdint.h>
#include "camera.h"
#include "esp_heap_caps.h"
#include "sdkconfig.h"

/* Prefer PSRAM for frame buffers when the chip has it. */
static inline void *camera_alloc_frame(size_t bytes)
{
#if CONFIG_SPIRAM
    void *p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p) {
        return p;
    }
#endif
    return heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

static inline void camera_free_frame(void *p)
{
    heap_caps_free(p);
}

#define CAMERA_FB_PIXELS   ((size_t)CAMERA_FRAME_W * (size_t)CAMERA_FRAME_H)
#define CAMERA_FB_BYTES    (CAMERA_FB_PIXELS * sizeof(uint16_t))
