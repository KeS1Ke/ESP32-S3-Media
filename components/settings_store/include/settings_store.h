/* ESP32-BOX3 settings persistence (NVS namespace "box3_set").
 * settings_store_init() is idempotent and safe to call before or after
 * wifi_init(): both use the default NVS partition, nvs_flash_init() is
 * refcount-free and returns ESP_OK when already initialised. */
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { bool auto_rotate; bool accent_cyan; } settings_t;

esp_err_t settings_store_init(void);
/* Fills *out; keys never written keep the caller's defaults. */
esp_err_t settings_store_load(settings_t *out);
esp_err_t settings_store_save(const settings_t *in);
/* Non-blocking latest-value command for UI callers. */
esp_err_t settings_store_request_save(const settings_t *in);
#ifdef __cplusplus
}
#endif
