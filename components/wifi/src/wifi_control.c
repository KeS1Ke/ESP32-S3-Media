/* A bounded command queue keeps provisioning/server/NVS waits off LVGL. */
#include "wifi.h"
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
#define LOCK() portENTER_CRITICAL(&s_mux)
#define UNLOCK() portEXIT_CRITICAL(&s_mux)
#define DELAY() vTaskDelay(pdMS_TO_TICKS(20))
#else
#include "host_os.h"
static CRITICAL_SECTION s_mux;
#define LOCK() EnterCriticalSection(&s_mux)
#define UNLOCK() LeaveCriticalSection(&s_mux)
#define DELAY() Sleep(20)
#endif

static wifi_command_t s_queue[8];
static unsigned s_read, s_write, s_count;
static bool s_ready;

esp_err_t wifi_request(wifi_command_t command)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    if (command < WIFI_CMD_ENABLE || command > WIFI_CMD_PROV_NEW_SESSION) return ESP_ERR_INVALID_ARG;
    LOCK();
    if (s_count == 8) { UNLOCK(); return ESP_ERR_NO_MEM; }
    s_queue[s_write] = command;
    s_write = (s_write + 1) % 8;
    s_count++;
    UNLOCK();
    return ESP_OK;
}

#ifdef ESP_PLATFORM
static void control_task(void *arg)
#else
static DWORD WINAPI control_task(LPVOID arg)
#endif
{
    (void)arg;
    for (;;) {
        LOCK();
        bool have = s_count != 0;
        wifi_command_t command = s_queue[s_read];
        if (have) { s_read = (s_read + 1) % 8; s_count--; }
        UNLOCK();
        if (have) {
            switch (command) {
            case WIFI_CMD_ENABLE: (void)wifi_set_enabled(true); break;
            case WIFI_CMD_DISABLE: (void)wifi_set_enabled(false); break;
            case WIFI_CMD_PROV_START: (void)wifi_prov_start(); break;
            case WIFI_CMD_PROV_STOP: (void)wifi_prov_stop(); break;
            case WIFI_CMD_FORGET: (void)wifi_forget(); break;
            case WIFI_CMD_PROV_NEW_SESSION: (void)wifi_prov_new_session(); break;
            }
        } else DELAY();
    }
#ifndef ESP_PLATFORM
    return 0;
#endif
}

esp_err_t wifi_control_start(void)
{
    if (s_ready) return ESP_OK;
#ifdef ESP_PLATFORM
    if (xTaskCreate(control_task, "wifi_control", 6144, NULL, 4, NULL) != pdPASS)
        return ESP_ERR_NO_MEM;
#else
    InitializeCriticalSection(&s_mux);
    HANDLE thread = CreateThread(NULL, 0, control_task, NULL, 0, NULL);
    if (!thread) return ESP_ERR_NO_MEM;
    CloseHandle(thread);
#endif
    s_ready = true;
    return ESP_OK;
}

static wifi_plan_key_handler_t s_key_handler;
void wifi_plan_key_register(wifi_plan_key_handler_t handler)
{
    if (!s_ready) return;
    LOCK(); s_key_handler = handler; UNLOCK();
}
esp_err_t wifi_plan_key_handle(const char *action, const char *plan, const char *key,
                              size_t length, char *mask, size_t cap, bool *has_key)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    LOCK(); wifi_plan_key_handler_t handler = s_key_handler; UNLOCK();
    if (!handler) return ESP_ERR_INVALID_STATE;
    return handler(action, plan, key, length, mask, cap, has_key);
}
