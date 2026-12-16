#include "settings_store.h"

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "settings_store";
#define SETTINGS_NAMESPACE "s3media_set"
static bool s_ready;

esp_err_t settings_control_start(void);

esp_err_t settings_store_init(void)
{
    if (s_ready) return ESP_OK;
    esp_err_t err = nvs_flash_init(); /* ESP_OK if wifi_init() already did it */
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS %s, erasing", esp_err_to_name(err));
        err = nvs_flash_erase();
        if (err == ESP_OK) err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs init failed: %s", esp_err_to_name(err));
        return err;
    }
    err = settings_control_start();
    s_ready = err == ESP_OK;
    return err;
}

static esp_err_t open_settings(nvs_open_mode_t mode, nvs_handle_t *handle)
{
    const esp_err_t err = settings_store_init();
    if (err != ESP_OK) return err;
    return nvs_open(SETTINGS_NAMESPACE, mode, handle);
}

esp_err_t settings_store_load(settings_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    const esp_err_t err = open_settings(NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK; /* first boot: preserve defaults */
    if (err != ESP_OK) return err;
    uint8_t v = 0;
    if (nvs_get_u8(h, "rot", &v) == ESP_OK) out->auto_rotate = v != 0;
    if (nvs_get_u8(h, "acc", &v) == ESP_OK) out->accent_cyan = v != 0;
    uint32_t mods = 0;
    if (nvs_get_u32(h, "mods", &mods) == ESP_OK) out->modules = mods & SETTINGS_MODULES_ALL;
    nvs_close(h);
    return ESP_OK;
}

esp_err_t settings_store_save(const settings_t *in)
{
    if (!in) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    esp_err_t err = open_settings(NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_u8(h, "rot", in->auto_rotate ? 1 : 0);
        if (err == ESP_OK) err = nvs_set_u8(h, "acc", in->accent_cyan ? 1 : 0);
        if (err == ESP_OK) err = nvs_set_u32(h, "mods", in->modules & SETTINGS_MODULES_ALL);
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    if (err != ESP_OK) ESP_LOGW(TAG, "save failed: %s", esp_err_to_name(err));
    return err;
}
