/* Latest settings snapshot, persisted by a worker rather than LVGL. */
#include "settings_store.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
static SemaphoreHandle_t s_lock;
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
    /* Drop any queued snapshot, then wait for the worker to go idle. The LVGL
       task is the only producer of save requests, so none can be queued while
       it waits here; a stale worker write can therefore never land after the
       blocking save that follows. */
    for (;;) {
        LOCK();
        s_dirty = false;
        TaskHandle_t worker = s_worker;
        UNLOCK();
        if (!worker) break;
        vTaskDelay(1);
    }
    return settings_store_save(in);
}

static void store_task(void *arg)
{
    (void)arg;
    for (;;) {
        LOCK();
        bool dirty = s_dirty;
        settings_t settings = s_pending;
        s_dirty = false;
        if (!dirty) s_worker = NULL;
        UNLOCK();
        if (!dirty) { vTaskDelete(NULL); return; }
        if (dirty) (void)settings_store_save(&settings);

    }
}

esp_err_t settings_control_start(void)
{
    if (s_ready) return ESP_OK;
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;
    s_ready = true;
    return ESP_OK;
}
