#include "board.h"
#include "esp_log.h"
#include "media.h"
#include "ui.h"

static const char *TAG = "box3_menu";

void app_main(void)
{
    ESP_LOGI(TAG, "Starting BOX3 LVGL 9 orientation-aware menu (320x240 initial)");
    board_init();
    /* Neither of these can report failure to the caller: a task that never
       started only shows up in the serial log. */
    media_start(board_i2c_bus(), board_aw9523());
    ui_start();
}
