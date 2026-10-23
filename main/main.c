#include "board.h"
#include "weather.h"
#include "ai_control.h"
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
    /* NVS first: settings_store and wifi share the default partition; both
       init paths are idempotent, and the module mask is read before any module
       can start. */
    settings_t settings = {.auto_rotate = true, .accent_cyan = false, .modules = SETTINGS_MODULES_ALL};
    if (settings_store_init() != ESP_OK || settings_store_load(&settings) != ESP_OK) {
        ESP_LOGW(TAG, "settings unavailable; every module stays enabled");
        settings.modules = SETTINGS_MODULES_ALL;
    }
    /* The saved mask decides which boot steps run. Wi-Fi serves the Setting
       page (its Wi-Fi entry and the voice/phone rows) and the plan monitor; the
       media suite is one task shared by Gallery, Video, Audio and Camera. */
    const bool wifi_module = SETTINGS_MODULE_ON(settings.modules, SETTINGS_MODULE_SETTING) ||
                             SETTINGS_MODULE_ON(settings.modules, SETTINGS_MODULE_PLANS);
    const bool media_module = SETTINGS_MODULE_ON(settings.modules, SETTINGS_MODULES_MEDIA);
    const bool plans_module = SETTINGS_MODULE_ON(settings.modules, SETTINGS_MODULE_PLANS);
    board_init(media_module);
    if (wifi_module) {
        /* No saved credentials: wait for on-device Wi-Fi setup in STA mode. */
        if (wifi_init() != ESP_OK) ESP_LOGW(TAG, "wifi_init failed");
    } else {
        ESP_LOGI(TAG, "Wi-Fi skipped: Setting and Plans are disabled");
    }
    /* Neither of these can report failure to the caller: a task that never
       started only shows up in the serial log. */
    if (media_module) {
        media_start(board_i2c_bus(), board_aw9523(),
                    SETTINGS_MODULE_ON(settings.modules, SETTINGS_MODULE_AUDIO));
    } else {
        ESP_LOGI(TAG, "Media skipped: Gallery, Video, Audio and Camera are disabled");
    }
    if (plans_module) {
        if (plan_monitor_start() != ESP_OK) ESP_LOGW(TAG, "plan monitor not started");
    } else {
        ESP_LOGI(TAG, "Plan monitor skipped: Plans is disabled");
    }
    /* Voice and phone control start idle and are enabled from Setting at
       runtime, so they cost only a mutex here and are not module-gated. */
    if (voice_control_init() != ESP_OK) ESP_LOGW(TAG, "voice control unavailable");
    if (ai_control_init() != ESP_OK) ESP_LOGW(TAG, "AI control unavailable");
    if (remote_control_init() != ESP_OK) ESP_LOGW(TAG, "phone control unavailable");
    if (SETTINGS_MODULE_ON(settings.modules, SETTINGS_MODULE_SETTING) && weather_init() != ESP_OK)
        ESP_LOGW(TAG, "weather unavailable");
    ui_start(settings.modules);
}
