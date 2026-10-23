#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "lvgl.h"

#define BOARD_LCD_WIDTH 320
#define BOARD_LCD_HEIGHT 240
#define BOARD_LCD_NATIVE_WIDTH 240
#define BOARD_LCD_NATIVE_HEIGHT 320
#define BOARD_LCD_DRAW_LINES 32

typedef enum {
    BOARD_ORIENT_LANDSCAPE = 0,
    BOARD_ORIENT_PORTRAIT,
    BOARD_ORIENT_LANDSCAPE_INV,
    BOARD_ORIENT_PORTRAIT_INV,
} board_orient_t;

/* I2C bus, AW9523 rails, ST7789, touch and accelerometer. */
void board_init(bool storage_enabled);

/* Boot mounts before LCD traffic; afterwards only the media task may retry.
   Reuses a successful mount. Does not format the card or scan its contents. */
esp_err_t board_sd_mount(void);

i2c_master_bus_handle_t board_i2c_bus(void);
i2c_master_dev_handle_t board_aw9523(void);

/* I2C0 is shared by the touch panel, the accelerometer, the expander and the
   codec. The IDF driver serializes single transfers, but a sequence that spans
   two transfers (touch command + read, expander read + write) must not be
   interleaved with another task's transfer: the touch controller can hold the
   bus between its command and its read, and an access landing in that gap can
   come back NACKed. Hold this around whole sequences, never across a sleep,
   and always pair it with board_i2c_unlock(). */
void board_i2c_lock(void);
void board_i2c_unlock(void);
esp_lcd_panel_handle_t board_lcd_panel(void);
/* AW9523 P1_0 is active-low. Preserves camera, codec and touch rails. */
esp_err_t board_lcd_backlight(bool enabled);

void board_lcd_bind(lv_display_t *display);
void board_lcd_flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels);
/* Best effort: gives up after about 50 ms and returns false. The deadline is 50 ms, but
   sleeping is tick-granular (10 ms at 100 Hz), so the worst-case wait is about 60 ms.
   Used before reconfiguring the panel, where a missed reconfiguration is recoverable. */
bool board_lcd_wait_idle(void);
/* Unbounded, and meant for lv_display_set_flush_wait_cb: LVGL calls that callback once
   and then clears disp->flushing unconditionally, so the callback itself has to wait.
   Never use this where a caller needs to carry on regardless.
   A transfer that never retires freezes more than the picture: the whole LVGL task stops
   here, so touch, rotation and page rebuilds stall with it. That is deliberate: a
   timeout would let LVGL swap a buffer DMA may still be reading. */
void board_lcd_flush_wait(void);
void *board_lcd_alloc(size_t size);

void board_touch_set_orientation(board_orient_t orientation);
void board_touch_read(lv_indev_t *indev, lv_indev_data_t *data);
bool board_touch_pressed(void);

bool board_accel_ready(void);
/* One candidate from the latest filtered sample. No debounce here: the caller keeps a
   candidate stable for ~400 ms (ui_shell) before switching. False means no usable
   candidate; keep the current screen orientation. */
bool board_accel_poll(board_orient_t *candidate);
bool board_accel_recover(void);
typedef void (*board_accel_changed_cb)(void);
void board_accel_on_changed(board_accel_changed_cb callback);

/* Physical keys (ATK schematic p.5/p.10): K0 = SW2/GPIO0 active-low,
   K1 = SW3/AW9523 P0_0 active-low, K2 = SW4/AW9523 P0_1 active-high. */
typedef enum {
    BOARD_KEY_K0 = 0,
    BOARD_KEY_K1 = 1,
    BOARD_KEY_K2 = 2,
} board_key_t;

#define BOARD_KEY_COUNT 3
#define BOARD_KEY_MASK(k) (1u << (unsigned)(k))

void board_keys_init(void);
/* Debounced held mask (bit set = pressed). */
uint32_t board_keys_level(void);
/* Call from the UI loop (~10–100 ms). Returns newly pressed edges after debounce.
   Also latches falling edges for board_keys_released(). */
uint32_t board_keys_poll(void);
/* Falling edges latched by the most recent board_keys_poll(). Cleared on read. */
uint32_t board_keys_released(void);
