#include "camera.h"
#include "camera_internal.h"

#include <string.h>

#include "esp_camera.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

/*
 * DVP backend: onboard GC0308 on J8 of the ATK_DNESP32S3B3 via espressif/esp32-camera.
 *
 * - Pins from the schematic (docs/器件.md, rework doc §1.2). XCLK comes from the
 *   on-board 24 MHz crystal (Y2), so pin_xclk = -1; xclk_freq_hz is still passed
 *   for the driver's timing estimates. RESET is AW9523 P1_7 (shared with touch),
 *   PWDN is not routed: both -1.
 * - SCCB reuses the I2C0 master bus already created by components/board
 *   (pin_sccb_sda = -1 + sccb_i2c_port = 0, needs CONFIG_SCCB_HARDWARE_I2C_DRIVER_NEW).
 *   GC0308 answers at 0x21. SCCB transfers take board_i2c_lock() through camera_sccb.c
 *   linker wrappers, preserving other devices' multi-transfer sequences.
 * - The 2.8 V rail (AW9523 P1_6) is switched on by board_io_init() and never off.
 * - QVGA RGB565 DMA uses an internal bounce buffer, not PSRAM.
 *   CONFIG_CAMERA_DMA_BUFFER_SIZE_MAX=8192 makes that buffer 7680 bytes, which
 *   fits the DMA heap left after SoftAP and the two LCD draw buffers (COM11:
 *   leftover blocks about 10 KB). Direct PSRAM DMA drops bytes while Wi-Fi or
 *   the panel holds the bus; one slipped byte in RGB565 is the pink block
 *   flicker. The frame buffers themselves stay in PSRAM. GPIO45/46 strapping
 *   pull-downs are cleared by esp32-camera's pin setup.
 * - The sensor runs QVGA RGB565, which is exactly CAMERA_FRAME_W x H. esp32-camera
 *   delivers RGB565 big-endian; the worker byte-swaps into a little-endian double
 *   buffer, so grab()/release() never touch driver frame buffers.
 *
 * open() is non-blocking: esp_camera_init() runs in the worker task.
 */

static const char *TAG = "camera_dvp";

#define CAM_PIN_PWDN   (-1)
#define CAM_PIN_RESET  (-1)
#define CAM_PIN_XCLK   (-1)
#define CAM_PIN_D0     7
#define CAM_PIN_D1     8
#define CAM_PIN_D2     9
#define CAM_PIN_D3     10
#define CAM_PIN_D4     11
#define CAM_PIN_D5     12
#define CAM_PIN_D6     4
#define CAM_PIN_D7     5
#define CAM_PIN_VSYNC  6
#define CAM_PIN_HREF   46
#define CAM_PIN_PCLK   45
#define CAM_SCCB_PORT  0
#define CAM_XCLK_HZ    24000000

#define CAMERA_WORKER_STACK 4096
#define CAMERA_WORKER_PRIO  5
#define CAMERA_CLOSE_WAIT_MS 5000

typedef struct {
    uint16_t *pixels;
    uint32_t seq;
    int64_t ts_us;
} cam_slot_t;

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static camera_state_t s_state = CAMERA_STATE_CLOSED;
static cam_slot_t s_slot[2];
static int s_ready = -1;   /* newest published slot, or -1 */
static int s_held = -1;    /* slot held by grab(), or -1 */
static uint32_t s_seq;
static int s_src_w;
static int s_src_h;
static int s_fps_x10;
static int64_t s_fps_window_us;
static int s_fps_count;

static TaskHandle_t s_worker;
static SemaphoreHandle_t s_worker_done;
static volatile bool s_stop;

static void set_state(camera_state_t st)
{
    portENTER_CRITICAL(&s_lock);
    s_state = st;
    portEXIT_CRITICAL(&s_lock);
}

static camera_state_t get_state(void)
{
    portENTER_CRITICAL(&s_lock);
    camera_state_t st = s_state;
    portEXIT_CRITICAL(&s_lock);
    return st;
}

static void free_slots(void)
{
    for (int i = 0; i < 2; i++) {
        camera_free_frame(s_slot[i].pixels);
        s_slot[i].pixels = NULL;
        s_slot[i].seq = 0;
    }
}

static esp_err_t alloc_slots(void)
{
    for (int i = 0; i < 2; i++) {
        s_slot[i].pixels = (uint16_t *)camera_alloc_frame(CAMERA_FB_BYTES);
        if (!s_slot[i].pixels) {
            free_slots();
            return ESP_ERR_NO_MEM;
        }
        s_slot[i].seq = 0;
    }
    return ESP_OK;
}

/* Big-endian RGB565 (esp32-camera) -> little-endian (camera.h / LVGL). */
static void swap565(uint16_t *dst, const uint8_t *src, size_t pixels)
{
    for (size_t i = 0; i < pixels; i++) {
        dst[i] = (uint16_t)((src[2 * i] << 8) | src[2 * i + 1]);
    }
}

static void note_fps(int64_t now)
{
    if (s_fps_window_us == 0) {
        s_fps_window_us = now;
    }
    s_fps_count++;
    int64_t dt = now - s_fps_window_us;
    if (dt >= 1000000) {
        int fps = (int)((int64_t)s_fps_count * 10000000 / dt);
        portENTER_CRITICAL(&s_lock);
        s_fps_x10 = fps;
        portEXIT_CRITICAL(&s_lock);
        s_fps_window_us = now;
        s_fps_count = 0;
    }
}

static esp_err_t sensor_init(void)
{
    const camera_config_t cfg = {
        .pin_pwdn = CAM_PIN_PWDN,
        .pin_reset = CAM_PIN_RESET,
        .pin_xclk = CAM_PIN_XCLK,
        .pin_sccb_sda = -1, /* reuse the I2C0 bus owned by components/board */
        .pin_sccb_scl = -1,
        .pin_d7 = CAM_PIN_D7,
        .pin_d6 = CAM_PIN_D6,
        .pin_d5 = CAM_PIN_D5,
        .pin_d4 = CAM_PIN_D4,
        .pin_d3 = CAM_PIN_D3,
        .pin_d2 = CAM_PIN_D2,
        .pin_d1 = CAM_PIN_D1,
        .pin_d0 = CAM_PIN_D0,
        .pin_vsync = CAM_PIN_VSYNC,
        .pin_href = CAM_PIN_HREF,
        .pin_pclk = CAM_PIN_PCLK,
        .xclk_freq_hz = CAM_XCLK_HZ,
        .ledc_timer = LEDC_TIMER_0,     /* unused: pin_xclk < 0 */
        .ledc_channel = LEDC_CHANNEL_0,
        .pixel_format = PIXFORMAT_RGB565,
        .frame_size = FRAMESIZE_QVGA,
        .jpeg_quality = 12,
        .fb_count = 2,
#if CONFIG_SPIRAM
        .fb_location = CAMERA_FB_IN_PSRAM,
#else
        .fb_location = CAMERA_FB_IN_DRAM,
#endif
        .grab_mode = CAMERA_GRAB_LATEST,
        .sccb_i2c_port = CAM_SCCB_PORT,
    };
    /* Do not call esp_camera_set_psram_mode(true). That path DMAs RGB565
       straight into PSRAM and tears the picture into pink blocks. */
    esp_err_t err = esp_camera_init(&cfg);
    if (err != ESP_OK) {
        return err;
    }
    sensor_t *sensor = esp_camera_sensor_get();
    if (!sensor || !sensor->set_pixformat || !sensor->get_reg ||
        sensor->set_pixformat(sensor, PIXFORMAT_RGB565) != 0) {
        ESP_LOGE(TAG, "GC0308 RGB565 setup failed");
        esp_camera_deinit();
        return ESP_FAIL;
    }
    /* set_pixformat leaves page 0 selected. Nibble 6 is RGB565; nibble 2 is
       YCbCr, which this preview would draw as pink and green blocks. */
    int fmt = sensor->get_reg(sensor, 0x24, 0x0f);
    if (fmt != 6) {
        ESP_LOGE(TAG, "GC0308 reg 0x24 format nibble %d, want 6 (RGB565)", fmt);
        esp_camera_deinit();
        return ESP_FAIL;
    }
    return ESP_OK;
}

static void worker_task(void *arg)
{
    (void)arg;
    esp_err_t err = sensor_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_camera_init failed: %s", esp_err_to_name(err));
        bool missing = (err == ESP_ERR_NOT_FOUND || err == ESP_ERR_CAMERA_NOT_DETECTED ||
                        err == ESP_ERR_CAMERA_NOT_SUPPORTED);
        if (!s_stop) {
            set_state(missing ? CAMERA_STATE_NO_DEVICE : CAMERA_STATE_ERROR);
        }
        goto out;
    }

    sensor_t *sensor = esp_camera_sensor_get();
    if (sensor) {
        ESP_LOGI(TAG, "sensor PID=0x%04x on SCCB 0x%02x", sensor->id.PID, sensor->slv_addr);
    }

    int bad = 0;
    while (!s_stop) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (!fb) {
            if (++bad >= 10 && !s_stop) {
                set_state(CAMERA_STATE_ERROR);
            }
            continue;
        }
        bad = 0;
        if (fb->format != PIXFORMAT_RGB565 || fb->width != CAMERA_FRAME_W ||
            fb->height != CAMERA_FRAME_H || fb->len < CAMERA_FB_BYTES) {
            ESP_LOGW(TAG, "unexpected frame %ux%u fmt=%d len=%u", (unsigned)fb->width,
                     (unsigned)fb->height, (int)fb->format, (unsigned)fb->len);
            esp_camera_fb_return(fb);
            continue;
        }

        /* Pick a slot that is neither held by the UI nor the newest published. */
        int dst = -1;
        portENTER_CRITICAL(&s_lock);
        for (int i = 0; i < 2; i++) {
            if (i != s_held && i != s_ready) {
                dst = i;
                break;
            }
        }
        if (dst < 0 && s_ready >= 0 && s_ready != s_held) {
            dst = s_ready; /* only one free: overwrite the stale ready frame */
            s_ready = -1;
        }
        portEXIT_CRITICAL(&s_lock);
        if (dst < 0) {
            esp_camera_fb_return(fb);
            continue;
        }

        swap565(s_slot[dst].pixels, fb->buf, CAMERA_FB_PIXELS);
        esp_camera_fb_return(fb);

        int64_t now = esp_timer_get_time();
        portENTER_CRITICAL(&s_lock);
        s_slot[dst].seq = ++s_seq;
        s_slot[dst].ts_us = now;
        s_ready = dst;
        s_src_w = CAMERA_FRAME_W;
        s_src_h = CAMERA_FRAME_H;
        if (s_state == CAMERA_STATE_OPENING || s_state == CAMERA_STATE_ERROR) {
            s_state = CAMERA_STATE_STREAMING;
        }
        portEXIT_CRITICAL(&s_lock);
        note_fps(now);
    }
    esp_camera_deinit();

out:
    s_worker = NULL;
    xSemaphoreGive(s_worker_done);
    vTaskDelete(NULL);
}

esp_err_t camera_open(void)
{
    if (get_state() != CAMERA_STATE_CLOSED || s_worker) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_worker_done) {
        s_worker_done = xSemaphoreCreateBinary();
        if (!s_worker_done) {
            return ESP_ERR_NO_MEM;
        }
    }
    xSemaphoreTake(s_worker_done, 0);

    esp_err_t err = alloc_slots();
    if (err != ESP_OK) {
        set_state(CAMERA_STATE_ERROR);
        return err;
    }
    s_ready = -1;
    s_held = -1;
    s_seq = 0;
    s_src_w = CAMERA_FRAME_W;
    s_src_h = CAMERA_FRAME_H;
    s_fps_x10 = 0;
    s_fps_window_us = 0;
    s_fps_count = 0;
    s_stop = false;
    set_state(CAMERA_STATE_OPENING);

    if (xTaskCreatePinnedToCore(worker_task, "cam_dvp", CAMERA_WORKER_STACK, NULL,
                                CAMERA_WORKER_PRIO, &s_worker, 1) != pdPASS) {
        s_worker = NULL;
        free_slots();
        set_state(CAMERA_STATE_ERROR);
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "open: backend=dvp (GC0308, non-blocking)");
    return ESP_OK;
}

void camera_close(void)
{
    if (get_state() == CAMERA_STATE_CLOSED) {
        return;
    }
    s_stop = true;
    if (s_worker && xSemaphoreTake(s_worker_done, pdMS_TO_TICKS(CAMERA_CLOSE_WAIT_MS)) != pdTRUE) {
        /* Worker stuck in the driver; leave its buffers alone, open() refuses until it exits. */
        ESP_LOGE(TAG, "close: worker did not stop in %d ms", CAMERA_CLOSE_WAIT_MS);
        set_state(CAMERA_STATE_CLOSED);
        return;
    }
    /* Prevent new grabs and wait for a current short pixel copy to release.
       A timeout keeps buffers alive, never frees a consumer-owned frame. */
    TickType_t start = xTaskGetTickCount();
    while (true) {
        portENTER_CRITICAL(&s_lock);
        bool held = s_held >= 0;
        portEXIT_CRITICAL(&s_lock);
        if (!held) break;
        if (xTaskGetTickCount() - start >= pdMS_TO_TICKS(CAMERA_CLOSE_WAIT_MS)) {
            set_state(CAMERA_STATE_ERROR);
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    portENTER_CRITICAL(&s_lock);
    s_ready = -1;
    s_fps_x10 = 0;
    portEXIT_CRITICAL(&s_lock);
    free_slots();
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
    out->backend = "dvp";
    portENTER_CRITICAL(&s_lock);
    bool live = s_state == CAMERA_STATE_STREAMING || s_state == CAMERA_STATE_OPENING;
    out->src_w = live ? s_src_w : 0;
    out->src_h = live ? s_src_h : 0;
    out->fps_x10 = s_fps_x10;
    portEXIT_CRITICAL(&s_lock);
}

bool camera_grab(camera_frame_t *out, uint32_t last_seq)
{
    if (!out) {
        return false;
    }
    portENTER_CRITICAL(&s_lock);
    int idx = s_ready;
    if (s_stop || s_state != CAMERA_STATE_STREAMING || s_held >= 0 || idx < 0 || !s_slot[idx].pixels || s_slot[idx].seq <= last_seq) {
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
    if (s_held >= 0 && (!frame || frame->pixels == s_slot[s_held].pixels)) {
        s_held = -1;
    }
    portEXIT_CRITICAL(&s_lock);
}

/* No native JPEG on this path: the still is the newest preview frame, RGB565 LE
   320x240 (is_jpeg=false); capture/ encodes it. */
esp_err_t camera_capture_still(camera_still_t *out, int timeout_ms)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    if (get_state() == CAMERA_STATE_CLOSED || get_state() == CAMERA_STATE_NO_DEVICE) {
        return ESP_ERR_INVALID_STATE;
    }

    TickType_t start = xTaskGetTickCount();
    camera_frame_t fr;
    while (!camera_grab(&fr, 0)) {
        if (timeout_ms <= 0 ||
            (xTaskGetTickCount() - start) >= pdMS_TO_TICKS(timeout_ms)) {
            return ESP_ERR_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    uint8_t *copy = (uint8_t *)camera_alloc_frame(CAMERA_FB_BYTES);
    if (!copy) {
        camera_release(&fr);
        return ESP_ERR_NO_MEM;
    }
    memcpy(copy, fr.pixels, CAMERA_FB_BYTES);
    camera_release(&fr);
    out->data = copy;
    out->len = CAMERA_FB_BYTES;
    out->width = CAMERA_FRAME_W;
    out->height = CAMERA_FRAME_H;
    out->is_jpeg = false;
    return ESP_OK;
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
