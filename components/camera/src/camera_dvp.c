#include "camera.h"
#include "camera_internal.h"

#include <string.h>

#include "esp_log.h"

/*
 * Optional DVP backend. BOX-3 has no routed DVP connector; keep the shape of an
 * esp32-camera wrapper so a hand-wired Pmod path can land later without API churn.
 * Until then everything reports NO_DEVICE / NOT_SUPPORTED.
 */

static const char *TAG = "camera_dvp";
static camera_state_t s_state = CAMERA_STATE_CLOSED;

esp_err_t camera_open(void)
{
    if (s_state != CAMERA_STATE_CLOSED) {
        return ESP_ERR_INVALID_STATE;
    }
    ESP_LOGW(TAG, "DVP backend stub: no sensor wired on BOX-3");
    s_state = CAMERA_STATE_NO_DEVICE;
    return ESP_OK;
}

void camera_close(void)
{
    s_state = CAMERA_STATE_CLOSED;
}

camera_state_t camera_state(void)
{
    return s_state;
}

void camera_info(camera_info_t *out)
{
    if (!out) {
        return;
    }
    out->backend = "dvp";
    out->src_w = 0;
    out->src_h = 0;
    out->fps_x10 = 0;
}

bool camera_grab(camera_frame_t *out, uint32_t last_seq)
{
    (void)out;
    (void)last_seq;
    return false;
}

void camera_release(const camera_frame_t *frame)
{
    (void)frame;
}

esp_err_t camera_capture_still(camera_still_t *out, int timeout_ms)
{
    (void)timeout_ms;
    if (out) {
        memset(out, 0, sizeof(*out));
    }
    return ESP_ERR_NOT_SUPPORTED;
}

void camera_still_free(camera_still_t *still)
{
    if (!still) {
        return;
    }
    camera_free_frame(still->data);
    still->data = NULL;
    still->len = 0;
}
