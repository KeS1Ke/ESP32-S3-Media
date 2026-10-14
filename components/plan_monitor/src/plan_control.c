/* One worker owns key/cache I/O and HTTPS. UI and portal only enqueue requests. */
#include "plan_monitor.h"
#include "wifi.h"
#include <string.h>
#include <time.h>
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

enum { CMD_NONE, CMD_REFRESH, CMD_SET, CMD_CLEAR };
static int s_command;
static unsigned s_generation;
static char s_key[USAGE_API_KEY_MAX + 1];
static bool s_ready;
static plan_monitor_info_t s_info;

void plan_monitor_info(plan_monitor_info_t *out)
{
    if (!out) return;
    if (!s_ready) { memset(out, 0, sizeof(*out)); out->result = OPENCODE_GO_HTTP; return; }
    LOCK(); *out = s_info; UNLOCK();
}

static esp_err_t request(int command, const char *key, size_t length)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    LOCK();
    /* Refresh never replaces an in-flight key change or an existing refresh. */
    if (command == CMD_REFRESH && s_info.busy) { UNLOCK(); return ESP_ERR_INVALID_STATE; }
    plan_monitor_secure_zero(s_key, sizeof(s_key));
    if (key) memcpy(s_key, key, length);
    s_command = command;
    s_generation++;
    s_info.busy = true;
    UNLOCK();
    return ESP_OK;
}

esp_err_t plan_monitor_refresh(void) { return request(CMD_REFRESH, NULL, 0); }
esp_err_t plan_monitor_clear_key(void) { return request(CMD_CLEAR, NULL, 0); }
esp_err_t plan_monitor_set_key(const char *key, size_t length)
{
    if (!key) return ESP_ERR_INVALID_ARG;
    if (length < USAGE_API_KEY_MIN || length > USAGE_API_KEY_MAX) return ESP_ERR_INVALID_SIZE;
    for (size_t i = 0; i < length; i++) {
        /* API keys are printable ASCII; reject NUL and header control bytes. */
        if ((unsigned char)key[i] < 0x21 || (unsigned char)key[i] > 0x7e)
            return ESP_ERR_INVALID_ARG;
    }
    return request(CMD_SET, key, length);
}

static esp_err_t portal_key(const char *action, const char *plan, const char *key,
                            size_t length, char *mask, size_t cap, bool *has_key)
{
    if (!plan || strcmp(plan, PLAN_ID_OPENCODE_GO)) return ESP_ERR_INVALID_ARG;
    esp_err_t err = ESP_OK;
    if (!strcmp(action, "set")) err = plan_monitor_set_key(key, length);
    else if (!strcmp(action, "clear")) err = plan_monitor_clear_key();
    else if (strcmp(action, "status")) return ESP_ERR_INVALID_ARG;
    plan_monitor_info_t info;
    plan_monitor_info(&info);
    *has_key = info.has_key;
    if (cap) { strncpy(mask, info.key_mask, cap - 1); mask[cap - 1] = 0; }
    return err;
}

static void fetch(plan_monitor_info_t *info, char *key)
{
    if (!info->has_key) { info->result = OPENCODE_GO_NO_KEY; return; }
    wifi_status_t wifi;
    wifi_get_status(&wifi);
    if (wifi.state != WIFI_ST_CONNECTED) { info->result = OPENCODE_GO_HTTP; return; }
    usage_snapshot_t snapshot;
    opencode_go_result_t result;
    esp_err_t err = opencode_go_fetch(key, &snapshot, 0, &result);
    info->result = result;
    if (err == ESP_OK) {
        info->snapshot = snapshot;
        info->has_snapshot = true;
        time_t now = time(NULL);
        info->fetched_unix = now > 1700000000 ? (int64_t)now : 0;
    }
}

#ifdef ESP_PLATFORM
static void plan_task(void *arg)
#else
static DWORD WINAPI plan_task(LPVOID arg)
#endif
{
    (void)arg;
    for (;;) {
        char key[USAGE_API_KEY_MAX + 1] = {0};
        LOCK();
        int command = s_command;
        unsigned generation = s_generation;
        s_command = CMD_NONE;
        if (command == CMD_SET) memcpy(key, s_key, sizeof(key));
        plan_monitor_secure_zero(s_key, sizeof(s_key));
        plan_monitor_info_t info = s_info;
        UNLOCK();
        if (command == CMD_NONE) { DELAY(); continue; }

        esp_err_t err = ESP_OK;
        if (command == CMD_SET) {
            err = usage_store_set_key(PLAN_ID_OPENCODE_GO, key, strlen(key));
            if (err == ESP_OK) {
                (void)usage_store_clear_cache(PLAN_ID_OPENCODE_GO);
                info.has_snapshot = false;
            }
        } else if (command == CMD_CLEAR) {
            err = usage_store_clear_key(PLAN_ID_OPENCODE_GO);
            if (err == ESP_OK) info.has_snapshot = false;
        }
        plan_monitor_secure_zero(key, sizeof(key));
        info.has_key = usage_store_get_key(PLAN_ID_OPENCODE_GO, key, sizeof(key)) == ESP_OK;
        info.key_mask[0] = 0;
        if (info.has_key) usage_store_mask_key(key, info.key_mask, sizeof(info.key_mask));
        if (err != ESP_OK) info.result = OPENCODE_GO_HTTP;
        else if (command == CMD_CLEAR) info.result = OPENCODE_GO_NO_KEY;
        else fetch(&info, key);
        plan_monitor_secure_zero(key, sizeof(key));

        LOCK(); bool current = generation == s_generation; UNLOCK();
        if (current && info.result == OPENCODE_GO_OK)
            (void)usage_store_save_cache(PLAN_ID_OPENCODE_GO, &info.snapshot, info.fetched_unix);
        LOCK();
        if (generation == s_generation) {
            info.busy = false;
            info.seq = s_info.seq + 1;
            s_info = info;
        }
        UNLOCK();
    }
#ifndef ESP_PLATFORM
    return 0;
#endif
}

esp_err_t plan_monitor_start(void)
{
    if (s_ready) return ESP_OK;
    esp_err_t err = usage_store_init();
    if (err != ESP_OK) return err;
#ifndef ESP_PLATFORM
    InitializeCriticalSection(&s_mux);
#endif
    char key[USAGE_API_KEY_MAX + 1] = {0};
    s_info.has_key = usage_store_get_key(PLAN_ID_OPENCODE_GO, key, sizeof(key)) == ESP_OK;
    if (s_info.has_key) usage_store_mask_key(key, s_info.key_mask, sizeof(s_info.key_mask));
    plan_monitor_secure_zero(key, sizeof(key));
    s_info.has_snapshot = s_info.has_key && usage_store_load_cache(PLAN_ID_OPENCODE_GO, &s_info.snapshot,
                                                &s_info.fetched_unix) == ESP_OK;
    s_info.result = s_info.has_key ? OPENCODE_GO_HTTP : OPENCODE_GO_NO_KEY;
#ifdef ESP_PLATFORM
    if (xTaskCreate(plan_task, "plan_monitor", 8192, NULL, 4, NULL) != pdPASS) return ESP_ERR_NO_MEM;
#else
    HANDLE thread = CreateThread(NULL, 0, plan_task, NULL, 0, NULL);
    if (!thread) return ESP_ERR_NO_MEM;
    CloseHandle(thread);
#endif
    s_ready = true;
    wifi_plan_key_register(portal_key);
    return ESP_OK;
}
