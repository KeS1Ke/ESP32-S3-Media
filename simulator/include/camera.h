#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif

#define CAMERA_FRAME_W 320   /* preview is always delivered at this size */
#define CAMERA_FRAME_H 240

typedef enum { CAMERA_STATE_CLOSED, CAMERA_STATE_OPENING, CAMERA_STATE_STREAMING,
               CAMERA_STATE_NO_DEVICE, CAMERA_STATE_ERROR } camera_state_t;

typedef struct {
    uint16_t *pixels;   /* RGB565 little-endian, width*height, owned by camera */
    int width, height;  /* == CAMERA_FRAME_W/H */
    uint32_t seq;       /* increments per new frame */
    int64_t  ts_us;
} camera_frame_t;

typedef struct {
    const char *backend;   /* "dvp", "none", "host-pattern", "host-file", "host-v4l2" */
    int src_w, src_h;      /* native source resolution */
    int fps_x10;           /* measured fps * 10 */
} camera_info_t;

/* Lifecycle. open() is non-blocking: it starts the backend task; poll state. */
esp_err_t camera_open(void);
void      camera_close(void);
camera_state_t camera_state(void);
void      camera_info(camera_info_t *out);

/* Latest preview frame. Returns false if no frame newer than *last_seq
   (pass 0 first). On true the frame stays valid until camera_release(). */
bool camera_grab(camera_frame_t *out, uint32_t last_seq);
void camera_release(const camera_frame_t *frame);

/* Full-quality still. is_jpeg=true only if a backend returns native JPEG; the
   DVP/GC0308 backend returns a copy of the latest RGB565 frame (is_jpeg=false).
   Buffer is malloc'd (PSRAM on target); caller frees with camera_still_free(). */
typedef struct { uint8_t *data; size_t len; int width, height; bool is_jpeg; } camera_still_t;
esp_err_t camera_capture_still(camera_still_t *out, int timeout_ms);
void      camera_still_free(camera_still_t *still);

#ifdef __cplusplus
}
#endif
