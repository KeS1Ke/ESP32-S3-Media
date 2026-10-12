#include "camera.h"
#include "camera_internal.h"

#include <string.h>

#include "esp_jpeg_dec.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "usb/usb_host.h"
#include "usb/uvc_host.h"

/*
 * BOX-3-DOCK UVC backend.
 *
 * open() is non-blocking: it kicks USB Host + UVC and a core-1 worker. Poll
 * camera_state() for OPENING → STREAMING / NO_DEVICE / ERROR.
 *
 * Preview path: UVC MJPEG frame_cb → queue → worker decodes (esp_new_jpeg,
 * scale to 320×240 RGB565 LE) into a double buffer. grab/release must not be
 * nested. Still path returns a copy of the latest native MJPEG when available.
 *
 * UI-thread calls (open/close/state/info/grab/release) stay under ~1 ms;
 * capture_still may block up to timeout_ms.
 */

static const char *TAG = "camera_uvc";

#define CAMERA_USB_PRIO           15
#define CAMERA_WORKER_PRIO        12
#define CAMERA_WORKER_STACK       8192
#define CAMERA_USB_LIB_STACK      4096
#define CAMERA_UVC_TASK_STACK     (4 * 1024)
#define CAMERA_FRAME_Q_LEN        3
#define CAMERA_OPEN_TIMEOUT_MS    8000
#define CAMERA_DEFAULT_SRC_W      640
#define CAMERA_DEFAULT_SRC_H      480
#define CAMERA_DEFAULT_FPS        15.0f
#define CAMERA_STILL_MAX          (200 * 1024)
#define CAMERA_JPG_MIN            40000
#define CAMERA_JPG_RATIO          6

#define UVC_ESTIMATE_JPG_SIZE(w, h) \
    ((((w) * (h) * 2) / CAMERA_JPG_RATIO) > CAMERA_JPG_MIN \
         ? (((w) * (h) * 2) / CAMERA_JPG_RATIO) \
         : CAMERA_JPG_MIN)

typedef struct {
    uint16_t *pixels;
    uint32_t  seq;
    int64_t   ts_us;
} cam_slot_t;

typedef enum {
    CAM_CMD_NONE = 0,
    CAM_CMD_STOP,
} cam_cmd_t;

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static camera_state_t s_state = CAMERA_STATE_CLOSED;
static int s_src_w;
static int s_src_h;
static int s_fps_x10;
static uint32_t s_seq;
static int64_t s_fps_window_us;
static int s_fps_count;

static cam_slot_t s_slot[2];
static int s_ready = -1;       /* index of newest decoded frame, or -1 */
static int s_held = -1;        /* index held by grab(), or -1 */
static int s_write;            /* next decode target (0/1) */

static uint8_t *s_still_jpeg;
static size_t s_still_jpeg_len;
static int s_still_w;
static int s_still_h;
static SemaphoreHandle_t s_still_mu;

static QueueHandle_t s_frame_q;
static QueueHandle_t s_cmd_q;
static TaskHandle_t s_worker;
static TaskHandle_t s_usb_lib;
static uvc_host_stream_hdl_t s_stream;
static bool s_host_installed;
static bool s_uvc_installed;
static bool s_dev_connected;
static uint8_t s_dev_addr;
static uint8_t s_stream_index;
static size_t s_frame_info_num;

static jpeg_dec_handle_t s_jpeg;

static void set_state(camera_state_t st)
{
    portENTER_CRITICAL(&s_lock);
    s_state = st;
    portEXIT_CRITICAL(&s_lock);
}

static camera_state_t get_state(void)
{
    camera_state_t st;
    portENTER_CRITICAL(&s_lock);
    st = s_state;
    portEXIT_CRITICAL(&s_lock);
    return st;
}

static void free_slots(void)
{
    for (int i = 0; i < 2; i++) {
        camera_free_frame(s_slot[i].pixels);
        s_slot[i].pixels = NULL;
        s_slot[i].seq = 0;
        s_slot[i].ts_us = 0;
    }
    s_ready = -1;
    s_held = -1;
    s_write = 0;
}

static esp_err_t alloc_slots(void)
{
    for (int i = 0; i < 2; i++) {
        s_slot[i].pixels = (uint16_t *)camera_alloc_frame(CAMERA_FB_BYTES);
        if (!s_slot[i].pixels) {
            free_slots();
            return ESP_ERR_NO_MEM;
        }
        memset(s_slot[i].pixels, 0, CAMERA_FB_BYTES);
    }
    return ESP_OK;
}

static void still_clear(void)
{
    if (s_still_mu && xSemaphoreTake(s_still_mu, pdMS_TO_TICKS(50)) == pdTRUE) {
        camera_free_frame(s_still_jpeg);
        s_still_jpeg = NULL;
        s_still_jpeg_len = 0;
        s_still_w = 0;
        s_still_h = 0;
        xSemaphoreGive(s_still_mu);
    }
}

static void still_store(const uint8_t *jpeg, size_t len, int w, int h)
{
    if (!jpeg || len == 0 || len > CAMERA_STILL_MAX || !s_still_mu) {
        return;
    }
    if (xSemaphoreTake(s_still_mu, 0) != pdTRUE) {
        return; /* UI may be capturing; skip quietly */
    }
    if (!s_still_jpeg || s_still_jpeg_len < len) {
        camera_free_frame(s_still_jpeg);
        s_still_jpeg = (uint8_t *)camera_alloc_frame(len);
        if (!s_still_jpeg) {
            s_still_jpeg_len = 0;
            xSemaphoreGive(s_still_mu);
            return;
        }
    }
    memcpy(s_still_jpeg, jpeg, len);
    s_still_jpeg_len = len;
    s_still_w = w;
    s_still_h = h;
    xSemaphoreGive(s_still_mu);
}

static void note_fps(void)
{
    int64_t now = esp_timer_get_time();
    if (s_fps_window_us == 0) {
        s_fps_window_us = now;
        s_fps_count = 0;
    }
    s_fps_count++;
    int64_t dt = now - s_fps_window_us;
    if (dt >= 1000000) {
        s_fps_x10 = (int)((s_fps_count * 10 * 1000000LL) / dt);
        s_fps_window_us = now;
        s_fps_count = 0;
    }
}

static bool decode_mjpeg_to_slot(const uint8_t *jpeg, size_t len, int src_w, int src_h, cam_slot_t *dst)
{
    if (!s_jpeg || !dst || !dst->pixels || !jpeg || len < 4) {
        return false;
    }

    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    cfg.scale.width = CAMERA_FRAME_W;
    cfg.scale.height = CAMERA_FRAME_H;
    cfg.rotate = JPEG_ROTATE_0D;
    cfg.block_enable = false;

    /* Re-open with scale each frame: source size can change after renegotiation. */
    jpeg_dec_close(s_jpeg);
    s_jpeg = NULL;
    if (jpeg_dec_open(&cfg, &s_jpeg) != JPEG_ERR_OK) {
        ESP_LOGE(TAG, "jpeg_dec_open failed");
        return false;
    }

    jpeg_dec_io_t io = {
        .inbuf = (uint8_t *)jpeg,
        .inbuf_len = (int)len,
        .outbuf = (uint8_t *)dst->pixels,
    };
    jpeg_dec_header_info_t info;
    if (jpeg_dec_parse_header(s_jpeg, &io, &info) != JPEG_ERR_OK) {
        ESP_LOGW(TAG, "jpeg header parse failed");
        return false;
    }
    if (src_w <= 0) {
        src_w = info.width;
    }
    if (src_h <= 0) {
        src_h = info.height;
    }
    s_src_w = src_w;
    s_src_h = src_h;

    int out_len = 0;
    if (jpeg_dec_get_outbuf_len(s_jpeg, &out_len) != JPEG_ERR_OK) {
        return false;
    }
    if (out_len > (int)CAMERA_FB_BYTES) {
        /* Scale path should land at 320x240; if not, refuse rather than overrun. */
        ESP_LOGW(TAG, "decode out_len %d > fb %u", out_len, (unsigned)CAMERA_FB_BYTES);
        return false;
    }

    if (jpeg_dec_process(s_jpeg, &io) != JPEG_ERR_OK) {
        ESP_LOGW(TAG, "jpeg_dec_process failed");
        return false;
    }

    dst->ts_us = esp_timer_get_time();
    portENTER_CRITICAL(&s_lock);
    s_seq++;
    dst->seq = s_seq;
    portEXIT_CRITICAL(&s_lock);
    note_fps();
    return true;
}

static bool frame_cb(const uvc_host_frame_t *frame, void *user_ctx)
{
    (void)user_ctx;
    if (!frame || !s_frame_q) {
        return true;
    }
    BaseType_t ok = xQueueSendToBack(s_frame_q, &frame, 0);
    if (ok != pdTRUE) {
        return true; /* drop: return ownership immediately */
    }
    return false; /* retained until uvc_host_frame_return */
}

static void stream_event_cb(const uvc_host_stream_event_data_t *event, void *user_ctx)
{
    (void)user_ctx;
    if (!event) {
        return;
    }
    switch (event->type) {
    case UVC_HOST_TRANSFER_ERROR:
        ESP_LOGE(TAG, "USB transfer error %s", esp_err_to_name(event->transfer_error.error));
        set_state(CAMERA_STATE_ERROR);
        break;
    case UVC_HOST_DEVICE_DISCONNECTED:
        ESP_LOGW(TAG, "UVC device disconnected");
        s_dev_connected = false;
        set_state(CAMERA_STATE_NO_DEVICE);
        if (event->device_disconnected.stream_hdl) {
            uvc_host_stream_close(event->device_disconnected.stream_hdl);
            if (s_stream == event->device_disconnected.stream_hdl) {
                s_stream = NULL;
            }
        }
        break;
    case UVC_HOST_FRAME_BUFFER_OVERFLOW:
        ESP_LOGW(TAG, "frame buffer overflow");
        break;
    case UVC_HOST_FRAME_BUFFER_UNDERFLOW:
        ESP_LOGW(TAG, "frame buffer underflow");
        break;
    default:
        break;
    }
}

static void usb_lib_task(void *arg)
{
    (void)arg;
    while (1) {
        uint32_t flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
        if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            usb_host_device_free_all();
        }
    }
}

static esp_err_t open_stream_and_start(void)
{
    unsigned h = (s_src_w > 0) ? (unsigned)s_src_w : CAMERA_DEFAULT_SRC_W;
    unsigned v = (s_src_h > 0) ? (unsigned)s_src_h : CAMERA_DEFAULT_SRC_H;

    uvc_host_stream_config_t cfg = {
        .event_cb = stream_event_cb,
        .frame_cb = frame_cb,
        .user_ctx = NULL,
        .usb = {
            .dev_addr = s_dev_addr,
            .vid = UVC_HOST_ANY_VID,
            .pid = UVC_HOST_ANY_PID,
            .uvc_stream_index = s_stream_index,
        },
        .vs_format = {
            .h_res = h,
            .v_res = v,
            .fps = CAMERA_DEFAULT_FPS,
            .format = UVC_VS_FORMAT_MJPEG,
        },
        .advanced = {
            .number_of_frame_buffers = CAMERA_FRAME_Q_LEN,
            .frame_size = UVC_ESTIMATE_JPG_SIZE(h, v),
            .frame_heap_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
            .number_of_urbs = 4,
            .urb_size = 10 * 1024,
            .user_frame_buffers = NULL,
        },
    };

    uvc_host_stream_hdl_t stream = NULL;
    esp_err_t err = uvc_host_stream_open(&cfg, pdMS_TO_TICKS(CAMERA_OPEN_TIMEOUT_MS), &stream);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "uvc_host_stream_open: %s", esp_err_to_name(err));
        return err;
    }
    err = uvc_host_stream_start(stream);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "uvc_host_stream_start: %s", esp_err_to_name(err));
        uvc_host_stream_close(stream);
        return err;
    }
    s_stream = stream;
    s_dev_connected = true;
    return ESP_OK;
}

static void pick_mjpeg_format(uint8_t dev_addr, uint8_t stream_index)
{
    size_t n = 0;
    if (uvc_host_get_frame_list(dev_addr, stream_index, NULL, &n) != ESP_OK || n == 0) {
        s_src_w = CAMERA_DEFAULT_SRC_W;
        s_src_h = CAMERA_DEFAULT_SRC_H;
        return;
    }
    uvc_host_frame_info_t *list = calloc(n, sizeof(*list));
    if (!list) {
        s_src_w = CAMERA_DEFAULT_SRC_W;
        s_src_h = CAMERA_DEFAULT_SRC_H;
        return;
    }
    size_t got = n;
    if (uvc_host_get_frame_list(dev_addr, stream_index, (uvc_host_frame_info_t(*)[])list, &got) != ESP_OK) {
        free(list);
        s_src_w = CAMERA_DEFAULT_SRC_W;
        s_src_h = CAMERA_DEFAULT_SRC_H;
        return;
    }

    /* Prefer MJPEG closest to 640x480 without going below 320x240. */
    int best = -1;
    unsigned best_score = UINT32_MAX;
    for (size_t i = 0; i < got; i++) {
        if (list[i].format != UVC_VS_FORMAT_MJPEG) {
            continue;
        }
        unsigned w = list[i].h_res;
        unsigned h = list[i].v_res;
        if (w < CAMERA_FRAME_W || h < CAMERA_FRAME_H) {
            continue;
        }
        unsigned score = (w >= 640 && h >= 480)
                             ? (w - 640) + (h - 480)
                             : 100000u + (w - CAMERA_FRAME_W) + (h - CAMERA_FRAME_H);
        if (score < best_score) {
            best_score = score;
            best = (int)i;
        }
    }
    if (best < 0) {
        /* Fall back to first MJPEG, else defaults. */
        for (size_t i = 0; i < got; i++) {
            if (list[i].format == UVC_VS_FORMAT_MJPEG) {
                best = (int)i;
                break;
            }
        }
    }
    if (best >= 0) {
        s_src_w = (int)list[best].h_res;
        s_src_h = (int)list[best].v_res;
        ESP_LOGI(TAG, "picked MJPEG %dx%d", s_src_w, s_src_h);
    } else {
        s_src_w = CAMERA_DEFAULT_SRC_W;
        s_src_h = CAMERA_DEFAULT_SRC_H;
    }
    free(list);
    s_frame_info_num = got;
}

static void uvc_driver_event_cb(const uvc_host_driver_event_data_t *event, void *user_ctx)
{
    (void)user_ctx;
    if (!event) {
        return;
    }
    if (event->type != UVC_HOST_DRIVER_EVENT_DEVICE_CONNECTED) {
        return;
    }
    ESP_LOGI(TAG, "UVC connected addr=%u stream=%u formats=%u",
             event->device_connected.dev_addr,
             event->device_connected.uvc_stream_index,
             (unsigned)event->device_connected.frame_info_num);
    s_dev_addr = event->device_connected.dev_addr;
    s_stream_index = event->device_connected.uvc_stream_index;
    s_frame_info_num = event->device_connected.frame_info_num;
    pick_mjpeg_format(s_dev_addr, s_stream_index);

    if (s_stream) {
        return; /* already streaming */
    }
    if (open_stream_and_start() == ESP_OK) {
        set_state(CAMERA_STATE_STREAMING);
    } else if (get_state() == CAMERA_STATE_OPENING) {
        /* Keep OPENING; worker may retry. If nothing ever connects we time out. */
    }
}

static void publish_slot(int idx)
{
    portENTER_CRITICAL(&s_lock);
    s_ready = idx;
    portEXIT_CRITICAL(&s_lock);
}

static void worker_task(void *arg)
{
    (void)arg;
    TickType_t open_deadline = xTaskGetTickCount() + pdMS_TO_TICKS(CAMERA_OPEN_TIMEOUT_MS);

    while (1) {
        cam_cmd_t cmd = CAM_CMD_NONE;
        if (s_cmd_q && xQueueReceive(s_cmd_q, &cmd, 0) == pdTRUE && cmd == CAM_CMD_STOP) {
            /* Return any retained UVC frames before tearing down the stream. */
            uvc_host_frame_t *pending = NULL;
            while (s_frame_q && xQueueReceive(s_frame_q, &pending, 0) == pdTRUE) {
                if (s_stream && pending) {
                    uvc_host_frame_return(s_stream, pending);
                }
            }
            break;
        }

        camera_state_t st = get_state();
        if (st == CAMERA_STATE_OPENING && !s_stream) {
            if ((int32_t)(xTaskGetTickCount() - open_deadline) >= 0) {
                ESP_LOGW(TAG, "open timeout — no UVC device");
                set_state(CAMERA_STATE_NO_DEVICE);
            }
        }

        uvc_host_frame_t *frame = NULL;
        if (!s_frame_q || xQueueReceive(s_frame_q, &frame, pdMS_TO_TICKS(100)) != pdTRUE) {
            continue;
        }
        if (!frame || !s_stream) {
            if (frame && s_stream) {
                uvc_host_frame_return(s_stream, frame);
            } else if (frame) {
                /* stream already gone; drop */
            }
            continue;
        }

        int dst = s_write;
        if (dst == s_held) {
            dst ^= 1; /* never overwrite a held buffer */
        }

        int src_w = (int)frame->vs_format.h_res;
        int src_h = (int)frame->vs_format.v_res;
        bool ok = decode_mjpeg_to_slot(frame->data, frame->data_len, src_w, src_h, &s_slot[dst]);
        if (ok) {
            still_store(frame->data, frame->data_len, src_w, src_h);
            publish_slot(dst);
            s_write = dst ^ 1;
            if (get_state() == CAMERA_STATE_OPENING) {
                set_state(CAMERA_STATE_STREAMING);
            }
        }
        uvc_host_frame_return(s_stream, frame);
    }

    if (s_stream) {
        uvc_host_stream_stop(s_stream);
        uvc_host_stream_close(s_stream);
        s_stream = NULL;
    }
    s_worker = NULL;
    vTaskDelete(NULL);
}

static esp_err_t ensure_host_uvc(void)
{
    if (!s_host_installed) {
        const usb_host_config_t host_config = {
            .skip_phy_setup = false,
            .intr_flags = ESP_INTR_FLAG_LOWMED,
        };
        esp_err_t err = usb_host_install(&host_config);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "usb_host_install: %s", esp_err_to_name(err));
            return err;
        }
        s_host_installed = true;
        if (!s_usb_lib) {
            BaseType_t ok = xTaskCreatePinnedToCore(usb_lib_task, "usb_lib", CAMERA_USB_LIB_STACK,
                                                    NULL, CAMERA_USB_PRIO, &s_usb_lib, 1);
            if (ok != pdPASS) {
                return ESP_ERR_NO_MEM;
            }
        }
    }

    if (!s_uvc_installed) {
        const uvc_host_driver_config_t uvc_cfg = {
            .driver_task_stack_size = CAMERA_UVC_TASK_STACK,
            .driver_task_priority = CAMERA_USB_PRIO + 1,
            .xCoreID = 1,
            .create_background_task = true,
            .event_cb = uvc_driver_event_cb,
            .user_ctx = NULL,
        };
        esp_err_t err = uvc_host_install(&uvc_cfg);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "uvc_host_install: %s", esp_err_to_name(err));
            return err;
        }
        s_uvc_installed = true;
    }
    return ESP_OK;
}

esp_err_t camera_open(void)
{
    camera_state_t st = get_state();
    if (st != CAMERA_STATE_CLOSED && st != CAMERA_STATE_NO_DEVICE && st != CAMERA_STATE_ERROR) {
        return ESP_ERR_INVALID_STATE;
    }

    if (!s_still_mu) {
        s_still_mu = xSemaphoreCreateMutex();
        if (!s_still_mu) {
            return ESP_ERR_NO_MEM;
        }
    }
    if (!s_frame_q) {
        s_frame_q = xQueueCreate(CAMERA_FRAME_Q_LEN, sizeof(uvc_host_frame_t *));
        if (!s_frame_q) {
            return ESP_ERR_NO_MEM;
        }
    }
    if (!s_cmd_q) {
        s_cmd_q = xQueueCreate(2, sizeof(cam_cmd_t));
        if (!s_cmd_q) {
            return ESP_ERR_NO_MEM;
        }
    }

    if (alloc_slots() != ESP_OK) {
        return ESP_ERR_NO_MEM;
    }

    jpeg_dec_config_t jcfg = DEFAULT_JPEG_DEC_CONFIG();
    jcfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    jcfg.scale.width = CAMERA_FRAME_W;
    jcfg.scale.height = CAMERA_FRAME_H;
    if (jpeg_dec_open(&jcfg, &s_jpeg) != JPEG_ERR_OK) {
        free_slots();
        return ESP_FAIL;
    }

    s_seq = 0;
    s_fps_x10 = 0;
    s_fps_window_us = 0;
    s_fps_count = 0;
    s_src_w = CAMERA_DEFAULT_SRC_W;
    s_src_h = CAMERA_DEFAULT_SRC_H;
    s_dev_connected = false;
    s_stream = NULL;

    set_state(CAMERA_STATE_OPENING);

    esp_err_t err = ensure_host_uvc();
    if (err != ESP_OK) {
        set_state(CAMERA_STATE_ERROR);
        jpeg_dec_close(s_jpeg);
        s_jpeg = NULL;
        free_slots();
        return err;
    }

    if (!s_worker) {
        BaseType_t ok = xTaskCreatePinnedToCore(worker_task, "cam_uvc", CAMERA_WORKER_STACK,
                                                NULL, CAMERA_WORKER_PRIO, &s_worker, 1);
        if (ok != pdPASS) {
            set_state(CAMERA_STATE_ERROR);
            jpeg_dec_close(s_jpeg);
            s_jpeg = NULL;
            free_slots();
            return ESP_ERR_NO_MEM;
        }
    }

    ESP_LOGI(TAG, "open: backend=uvc (non-blocking)");
    return ESP_OK;
}

void camera_close(void)
{
    if (get_state() == CAMERA_STATE_CLOSED) {
        return;
    }

    if (s_cmd_q && s_worker) {
        cam_cmd_t cmd = CAM_CMD_STOP;
        xQueueSend(s_cmd_q, &cmd, pdMS_TO_TICKS(50));
        /* Wait briefly for worker to tear down the stream. */
        for (int i = 0; i < 50 && s_worker; i++) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }

    if (s_stream) {
        uvc_host_stream_stop(s_stream);
        uvc_host_stream_close(s_stream);
        s_stream = NULL;
    }

    /* Drain any retained frames. */
    if (s_frame_q) {
        uvc_host_frame_t *frame = NULL;
        while (xQueueReceive(s_frame_q, &frame, 0) == pdTRUE) {
            /* stream already closed — nothing to return */
            (void)frame;
        }
    }

    if (s_jpeg) {
        jpeg_dec_close(s_jpeg);
        s_jpeg = NULL;
    }

    still_clear();
    free_slots();
    s_held = -1;
    s_ready = -1;
    set_state(CAMERA_STATE_CLOSED);
    ESP_LOGI(TAG, "closed");
}

camera_state_t camera_state(void)
{
    return get_state();
}

void camera_info(camera_info_t *out)
{
    if (!out) {
        return;
    }
    out->backend = "uvc";
    portENTER_CRITICAL(&s_lock);
    out->src_w = s_src_w;
    out->src_h = s_src_h;
    out->fps_x10 = s_fps_x10;
    portEXIT_CRITICAL(&s_lock);
}

bool camera_grab(camera_frame_t *out, uint32_t last_seq)
{
    if (!out) {
        return false;
    }
    portENTER_CRITICAL(&s_lock);
    if (s_held >= 0) {
        portEXIT_CRITICAL(&s_lock);
        return false; /* must release first */
    }
    int idx = s_ready;
    if (idx < 0 || !s_slot[idx].pixels || s_slot[idx].seq <= last_seq) {
        portEXIT_CRITICAL(&s_lock);
        return false;
    }
    s_held = idx;
    out->pixels = s_slot[idx].pixels;
    out->width = CAMERA_FRAME_W;
    out->height = CAMERA_FRAME_H;
    out->seq = s_slot[idx].seq;
    out->ts_us = s_slot[idx].ts_us;
    portEXIT_CRITICAL(&s_lock);
    return true;
}

void camera_release(const camera_frame_t *frame)
{
    portENTER_CRITICAL(&s_lock);
    if (s_held >= 0 && frame && frame->pixels == s_slot[s_held].pixels) {
        s_held = -1;
    } else if (s_held >= 0 && !frame) {
        s_held = -1;
    }
    portEXIT_CRITICAL(&s_lock);
}

esp_err_t camera_capture_still(camera_still_t *out, int timeout_ms)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    if (!s_still_mu) {
        return ESP_ERR_INVALID_STATE;
    }

    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms > 0 ? timeout_ms : 1);
    for (;;) {
        if (xSemaphoreTake(s_still_mu, pdMS_TO_TICKS(20)) == pdTRUE) {
            if (s_still_jpeg && s_still_jpeg_len > 0) {
                uint8_t *copy = (uint8_t *)camera_alloc_frame(s_still_jpeg_len);
                if (!copy) {
                    xSemaphoreGive(s_still_mu);
                    return ESP_ERR_NO_MEM;
                }
                memcpy(copy, s_still_jpeg, s_still_jpeg_len);
                out->data = copy;
                out->len = s_still_jpeg_len;
                out->width = s_still_w;
                out->height = s_still_h;
                out->is_jpeg = true;
                xSemaphoreGive(s_still_mu);
                return ESP_OK;
            }
            xSemaphoreGive(s_still_mu);
        }
        if (timeout_ms <= 0 || (int32_t)(xTaskGetTickCount() - deadline) >= 0) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    /* Fallback: copy current RGB565 preview as a raw still (not JPEG). */
    camera_frame_t fr;
    if (camera_grab(&fr, 0)) {
        size_t nbytes = CAMERA_FB_BYTES;
        uint8_t *copy = (uint8_t *)camera_alloc_frame(nbytes);
        if (!copy) {
            camera_release(&fr);
            return ESP_ERR_NO_MEM;
        }
        memcpy(copy, fr.pixels, nbytes);
        camera_release(&fr);
        out->data = copy;
        out->len = nbytes;
        out->width = CAMERA_FRAME_W;
        out->height = CAMERA_FRAME_H;
        out->is_jpeg = false;
        return ESP_OK;
    }
    return ESP_ERR_TIMEOUT;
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
