/* Latest settings snapshot, persisted by a worker rather than LVGL. */
#include "settings_store.h"
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
#define LOCK() portENTER_CRITICAL(&s_mux)
#define UNLOCK() portEXIT_CRITICAL(&s_mux)
#define DELAY() vTaskDelay(pdMS_TO_TICKS(50))
#else
#include "host_os.h"
static CRITICAL_SECTION s_mux;
#define LOCK() EnterCriticalSection(&s_mux)
#define UNLOCK() LeaveCriticalSection(&s_mux)
#define DELAY() Sleep(50)
#endif
static settings_t s_pending;
static bool s_dirty, s_ready;

esp_err_t settings_store_request_save(const settings_t *in)
{
    if (!in) return ESP_ERR_INVALID_ARG;
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    LOCK(); s_pending = *in; s_dirty = true; UNLOCK();
    return ESP_OK;
}

#ifdef ESP_PLATFORM
static void store_task(void *arg)
#else
static DWORD WINAPI store_task(LPVOID arg)
#endif
{
    (void)arg;
    for (;;) {
        LOCK();
        bool dirty = s_dirty;
        settings_t settings = s_pending;
        s_dirty = false;
        UNLOCK();
        if (dirty) (void)settings_store_save(&settings);
        DELAY();
    }
#ifndef ESP_PLATFORM
    return 0;
#endif
}

esp_err_t settings_control_start(void)
{
    if (s_ready) return ESP_OK;
#ifdef ESP_PLATFORM
    if (xTaskCreate(store_task, "settings_store", 4096, NULL, 3, NULL) != pdPASS)
        return ESP_ERR_NO_MEM;
#else
    InitializeCriticalSection(&s_mux);
    HANDLE thread = CreateThread(NULL, 0, store_task, NULL, 0, NULL);
    if (!thread) return ESP_ERR_NO_MEM;
    CloseHandle(thread);
#endif
    s_ready = true;
    return ESP_OK;
}
