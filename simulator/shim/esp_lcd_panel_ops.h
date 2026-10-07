/* Panel handle type plus the two ST7789 orientation calls ui_shell.c makes.
   On the host there is no panel: the calls are recorded and succeed, and the
   visible rotation comes from lv_display_set_resolution(). */
#pragma once

#include "esp_err.h"

typedef struct esp_lcd_panel_t {
    int unused;
} *esp_lcd_panel_handle_t;

esp_err_t esp_lcd_panel_swap_xy(esp_lcd_panel_handle_t panel, int swap_axes);
esp_err_t esp_lcd_panel_mirror(esp_lcd_panel_handle_t panel, int mirror_x, int mirror_y);
