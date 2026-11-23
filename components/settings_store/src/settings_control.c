/* Latest settings snapshot, persisted by a worker rather than LVGL. */
#include "settings_store.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_write_lock;
static TaskHandle_t s_worker;
#define LOCK() xSemaphoreTake(s_lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_lock)
static void store_task(void *arg);
static settings_t s_pending;
static bool s_dirty, s_ready;

esp_err_t settings_store_request_save(const settings_t *in)
{
    if (!in) return ESP_ERR_INVALID_ARG;
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    LOCK();
    if (!s_worker && xTaskCreate(store_task, "settings_store", 4096, NULL, 3, &s_worker) != pdPASS) {
        s_worker = NULL; UNLOCK(); return ESP_ERR_NO_MEM;
    }
    s_pending = *in; s_dirty = true; UNLOCK();
    return ESP_OK;
}

esp_err_t settings_store_save_now(const settings_t *in)
{
    if (!in) return ESP_ERR_INVALID_ARG;
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    /* Serialize with any in-flight write before discarding the queued value. */
    xSemaphoreTake(s_write_lock, portMAX_DELAY);
    LOCK();
    s_dirty = false;
    UNLOCK();
    esp_err_t err = settings_store_save(in);
    xSemaphoreGive(s_write_lock);
    return err;
}

static void store_task(void *arg)
{
    (void)arg;
    for (;;) {
        xSemaphoreTake(s_write_lock, portMAX_DELAY);
        LOCK();
        bool dirty = s_dirty;
        settings_t settings = s_pending;
        s_dirty = false;
        if (!dirty) s_worker = NULL;
        UNLOCK();
        if (dirty) {
            const esp_err_t err = settings_store_save(&settings);
            if (err != ESP_OK) ESP_LOGW("settings_store", "async save failed: %s", esp_err_to_name(err));
        }
        xSemaphoreGive(s_write_lock);
        if (!dirty) { vTaskDelete(NULL); return; }
    }
}

esp_err_t settings_control_start(void)
{
    if (s_ready) return ESP_OK;
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;
    s_write_lock = xSemaphoreCreateMutex();
    if (!s_write_lock) {
        vSemaphoreDelete(s_lock);
        s_lock = NULL;
        return ESP_ERR_NO_MEM;
    }
    s_ready = true;
    return ESP_OK;
}
