#include "board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "media.h"
#include "settings_store.h"
#include "ui.h"
#include "wifi.h"

static const char *TAG = "box3_menu";

/* wifi_init() never reads the card: import /sdcard/wifi.txt each time the SD
   card (re)mounts. Only the result code is logged -- never SSID/password. */
static void wifi_cfg_task(void *arg)
{
    (void)arg;
    bool was_ready = false;
    while (true) {
        const bool ready = media_sd_ready();
        if (ready && !was_ready) {
            esp_err_t err = wifi_import_cfgfile();
            if (err == ESP_OK) ESP_LOGI(TAG, "wifi.txt imported");
            else if (err != ESP_ERR_NOT_FOUND) ESP_LOGW(TAG, "wifi.txt import: %s", esp_err_to_name(err));
        }
        was_ready = ready;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Starting BOX3 LVGL 9 orientation-aware menu (320x240 initial)");
    board_init();
    /* NVS first: settings_store and wifi share the default partition; both
       init paths are idempotent. */
    if (settings_store_init() != ESP_OK) ESP_LOGW(TAG, "settings will not persist");
    if (wifi_init() != ESP_OK) ESP_LOGW(TAG, "wifi_init failed");
    /* Neither of these can report failure to the caller: a task that never
       started only shows up in the serial log. */
    media_start(board_i2c_bus(), board_aw9523());
    ui_start();
    xTaskCreate(wifi_cfg_task, "wifi_cfg", 4096, NULL, 2, NULL);
}
