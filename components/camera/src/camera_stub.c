#include "camera.h"
#include "camera_internal.h"

#include <string.h>

#include "esp_log.h"

static const char *TAG = "camera_stub";
static camera_state_t s_state = CAMERA_STATE_CLOSED;

esp_err_t camera_open(void)
{
    if (s_state != CAMERA_STATE_CLOSED) {
        return ESP_ERR_INVALID_STATE;
    }
    s_state = CAMERA_STATE_NO_DEVICE;
    ESP_LOGI(TAG, "open: backend=none -> NO_DEVICE");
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
    return ESP_ERR_NOT_FOUND;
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
