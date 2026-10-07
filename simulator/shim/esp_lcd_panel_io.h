/* esp_lcd panel IO handle type only (board.h declares board_lcd_io()). The host
   stand-in object is a real (empty) struct so it can be defined once. */
#pragma once

struct esp_lcd_panel_io_t {
    int unused;
};

typedef struct esp_lcd_panel_io_t *esp_lcd_panel_io_handle_t;
