/* A bounded command queue keeps provisioning/server/NVS waits off LVGL. */
#include "wifi_priv.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_worker;
#define LOCK() xSemaphoreTake(s_lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_lock)
static void control_task(void *arg);

typedef struct { wifi_command_t command; char ssid[33], pass[65]; } request_t;
static request_t s_queue[8];
static unsigned s_read, s_write, s_count;
static bool s_ready;
static uint32_t s_done;
static wifi_command_t s_last_command;
static esp_err_t s_last_error;

static esp_err_t enqueue(const request_t *request)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    LOCK();
    if (s_count == 8) { UNLOCK(); return ESP_ERR_NO_MEM; }
    if (!s_worker && xTaskCreate(control_task, "wifi_control", 6144, NULL, 4, &s_worker) != pdPASS) {
        s_worker = NULL; UNLOCK(); return ESP_ERR_NO_MEM;
    }
    s_queue[s_write] = *request;
    s_write = (s_write + 1) % 8;
    s_count++;
    UNLOCK();
    return ESP_OK;
}

esp_err_t wifi_request(wifi_command_t command)
{
    if (command < WIFI_CMD_ENABLE || command > WIFI_CMD_SCAN) return ESP_ERR_INVALID_ARG;
    request_t request = {.command = command};
    return enqueue(&request);
}

esp_err_t wifi_request_connect(const char *ssid, const char *pass)
{
    if (!ssid || !pass) return ESP_ERR_INVALID_ARG;
    size_t sl = strlen(ssid), pl = strlen(pass);
    if (!sl || sl > 32 || pl > 63 || (pl && pl < 8)) return ESP_ERR_INVALID_ARG;
    request_t request = {.command = WIFI_CMD_CONNECT};
    memcpy(request.ssid, ssid, sl + 1);
    memcpy(request.pass, pass, pl + 1);
    esp_err_t err = enqueue(&request);
    wifi_secure_zero(&request, sizeof(request));
    return err;
}

void wifi_request_status(uint32_t *seq, wifi_command_t *command, esp_err_t *error)
{
    LOCK();
    *seq = s_done; *command = s_last_command; *error = s_last_error;
    UNLOCK();
}

static void control_task(void *arg)
{
    (void)arg;
    for (;;) {
        request_t request = {0};
        LOCK();
        bool have = s_count != 0;
        if (have) {
            request = s_queue[s_read];
            wifi_secure_zero(&s_queue[s_read], sizeof(request));
            s_read = (s_read + 1) % 8; s_count--;
        }
        if (!have) s_worker = NULL;
        UNLOCK();
        if (have) {
            esp_err_t err = ESP_ERR_INVALID_ARG;
            switch (request.command) {
            case WIFI_CMD_ENABLE: err = wifi_set_enabled(true); break;
            case WIFI_CMD_DISABLE: err = wifi_set_enabled(false); break;
            case WIFI_CMD_PROV_START: err = wifi_prov_start(); break;
            case WIFI_CMD_PROV_STOP: err = wifi_prov_stop(); break;
            case WIFI_CMD_FORGET: err = wifi_forget(); break;
            case WIFI_CMD_PROV_NEW_SESSION: err = wifi_prov_new_session(); break;
            case WIFI_CMD_SCAN: err = wifi_scan_start(); break;
            case WIFI_CMD_CONNECT:
                err = wifi_prov_stop();
                if (err == ESP_OK) err = wifi_connect(request.ssid, request.pass, true);
                break;
            }
            LOCK();
            s_last_command = request.command; s_last_error = err; ++s_done;
            UNLOCK();
            wifi_secure_zero(&request, sizeof(request));
        } else { vTaskDelete(NULL); return; }
    }
}

esp_err_t wifi_control_start(void)
{
    if (s_ready) return ESP_OK;
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;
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
