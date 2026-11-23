#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define CONFIG_SPIRAM 1
#define CONFIG_CAMERA_CONVERTER_ENABLED 0
#define ESP_ERR_CAMERA_NOT_DETECTED 0x20001
#define ESP_ERR_CAMERA_NOT_SUPPORTED 0x20002

enum { LEDC_TIMER_0, LEDC_CHANNEL_0, PIXFORMAT_RGB565, FRAMESIZE_QVGA,
       CAMERA_FB_IN_PSRAM, CAMERA_GRAB_LATEST };

typedef struct {
    int pin_pwdn, pin_reset, pin_xclk, pin_sccb_sda, pin_sccb_scl;
    int pin_d7, pin_d6, pin_d5, pin_d4, pin_d3, pin_d2, pin_d1, pin_d0;
    int pin_vsync, pin_href, pin_pclk;
    int xclk_freq_hz, ledc_timer, ledc_channel, pixel_format, frame_size;
    int jpeg_quality, fb_count, fb_location, grab_mode, sccb_i2c_port, jpeg_buffer_size;
} camera_config_t;

typedef struct sensor {
    int (*set_pixformat)(struct sensor *, int);
    int (*get_reg)(struct sensor *, int, int);
    struct { unsigned PID; } id;
    unsigned slv_addr;
} sensor_t;

typedef struct {
    uint8_t *buf;
    size_t len, width, height;
    int format;
} camera_fb_t;

esp_err_t esp_camera_init(const camera_config_t *config);
esp_err_t esp_camera_deinit(void);
sensor_t *esp_camera_sensor_get(void);
camera_fb_t *esp_camera_fb_get(void);
void esp_camera_fb_return(camera_fb_t *frame);
