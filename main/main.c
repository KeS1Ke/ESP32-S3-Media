#include "board.h"
#include "esp_log.h"
#include "resource_guard.h"
#include "media.h"
#include "settings_store.h"
#include "ui.h"
#include "voice_control.h"
#include "remote_control.h"
#include "wifi.h"
#include "plan_monitor.h"

static const char *TAG = "box3_menu";

void app_main(void)
{
    ESP_LOGI(TAG, "Starting BOX3 LVGL 9 orientation-aware menu (320x240 initial)");
    resource_guard_boot_report();
    board_init();
    /* NVS first: settings_store and wifi share the default partition; both
       init paths are idempotent. */
    if (settings_store_init() != ESP_OK) ESP_LOGW(TAG, "settings will not persist");
    /* No saved credentials: wait for on-device Wi-Fi setup in STA mode. */
    if (wifi_init() != ESP_OK) ESP_LOGW(TAG, "wifi_init failed");
    /* Neither of these can report failure to the caller: a task that never
       started only shows up in the serial log. */
    media_start(board_i2c_bus(), board_aw9523());
    if (plan_monitor_start() != ESP_OK) ESP_LOGW(TAG, "plan monitor not started");
    if (voice_control_init() != ESP_OK) ESP_LOGW(TAG, "voice control unavailable");
    if (remote_control_init() != ESP_OK) ESP_LOGW(TAG, "phone control unavailable");
    ui_start();
}
