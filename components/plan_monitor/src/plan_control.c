/* One worker owns key/cache I/O and HTTPS. UI and portal only enqueue requests. */
#include "plan_monitor.h"
#include "wifi.h"
#include <string.h>
#include <time.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/timers.h"
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_worker;
static TimerHandle_t s_timer;
#define LOCK() xSemaphoreTake(s_lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_lock)
static void plan_task(void *arg);
#define USAGE_REFRESH_MS (15u * 60u * 1000u)

enum { CMD_NONE, CMD_REFRESH, CMD_SET, CMD_CLEAR };
static int s_command;
static unsigned s_generation;
static char s_key[USAGE_API_KEY_MAX + 1];
static bool s_ready;
static plan_monitor_info_t s_info;
static TickType_t s_next_refresh;

static void arm_usage_refresh(void)
{
    LOCK();
    s_next_refresh = xTaskGetTickCount() + pdMS_TO_TICKS(USAGE_REFRESH_MS);
    UNLOCK();
}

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
    if (!s_worker && xTaskCreate(plan_task, "plan_monitor", 16384, NULL, 4, &s_worker) != pdPASS) {
        s_worker = NULL; UNLOCK(); return ESP_ERR_NO_MEM;
    }
    plan_monitor_secure_zero(s_key, sizeof(s_key));
    if (key) memcpy(s_key, key, length);
    s_command = command;
    s_generation++;
    s_info.busy = true;
    if (command == CMD_SET || command == CMD_CLEAR) {
        /* Drop the previous plan's usage immediately. The worker then replaces
         * the single stored key; an in-flight fetch of the old key must stop. */
        opencode_go_abort_fetch();
        s_info.has_snapshot = false;
        memset(&s_info.snapshot, 0, sizeof(s_info.snapshot));
        if (command == CMD_SET && key) {
            s_info.has_key = true;
            usage_store_mask_key(key, s_info.key_mask, sizeof(s_info.key_mask));
        } else {
            s_info.has_key = false;
            s_info.key_mask[0] = '\0';
            s_info.result = OPENCODE_GO_NO_KEY;
        }
        s_info.seq++;
    }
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
    plan_monitor_info_t info;
    plan_monitor_info(&info);
    uint32_t seq = info.seq;
    esp_err_t err = ESP_OK;
    if (!strcmp(action, "set")) err = plan_monitor_set_key(key, length);
    else if (!strcmp(action, "clear")) err = plan_monitor_clear_key();
    else if (strcmp(action, "status")) return ESP_ERR_INVALID_ARG;
    /* set/clear only enqueue. The worker publishes has_key before HTTPS;
     * wait so this response can say Saved instead of racing that publish. */
    if (err == ESP_OK && strcmp(action, "status")) {
        for (int i = 0; i < 25 && info.seq == seq; i++) {
            vTaskDelay(pdMS_TO_TICKS(20));
            plan_monitor_info(&info);
        }
    } else {
        plan_monitor_info(&info);
    }
    *has_key = info.has_key;
    if (cap) { strncpy(mask, info.key_mask, cap - 1); mask[cap - 1] = 0; }
    return err;
}

static void fetch(plan_monitor_info_t *info, char *key)
{
    if (!info->has_key) { info->result = OPENCODE_GO_NO_KEY; return; }
    wifi_status_t wifi;
    wifi_get_status(&wifi);
    if (wifi.state != WIFI_ST_CONNECTED) {
        ESP_LOGW("opencode_go", "plan=opencode_go skip fetch: wifi not connected");
        info->result = OPENCODE_GO_HTTP;
        return;
    }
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

static void plan_task(void *arg)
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
        if (command == CMD_NONE) {
            /* Recheck under the same mutex used by request(): never drop a
               key change arriving as the worker prepares to retire. */
            LOCK();
            bool idle = s_command == CMD_NONE;
            if (idle) s_worker = NULL;
            UNLOCK();
            if (idle) { vTaskDelete(NULL); return; }
            continue;
        }

        esp_err_t err = ESP_OK;
        if (command == CMD_SET || command == CMD_CLEAR) {
            LOCK();
            bool first = generation == s_generation;
            UNLOCK();
            if (!first) {
                plan_monitor_secure_zero(key, sizeof(key));
                continue;
            }
        }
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
        /* Publish the key before HTTPS. A usage fetch can take the full
         * timeout; the portal polls status and must not wait on that. */
        if (command == CMD_SET || command == CMD_CLEAR) {
            LOCK();
            bool still = generation == s_generation;
            if (still) {
                s_info.has_key = info.has_key;
                s_info.has_snapshot = info.has_snapshot;
                memcpy(s_info.key_mask, info.key_mask, sizeof(s_info.key_mask));
                s_info.seq++;
            }
            UNLOCK();
            if (!still) {
                plan_monitor_secure_zero(key, sizeof(key));
                continue;
            }
            /* This command is the one that owns the stored key. A newer set
             * will raise the abort flag again. */
            opencode_go_fetch_begin();
            /* Portal httpd is higher priority and is blocked in a short wait
             * for seq. Yield so it can send 200 before TLS starts; a fetch
             * panic or a multi-second handshake must not eat that response. */
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        if (err == ESP_OK && command != CMD_CLEAR) fetch(&info, key);
        /* 15 minutes is the success period. A connect failure must not wait
         * that long or the screen stays Offline after one dead family. */
        if (command == CMD_SET || command == CMD_REFRESH) {
            if (info.result == OPENCODE_GO_OK) arm_usage_refresh();
            else { LOCK(); s_next_refresh = xTaskGetTickCount() + pdMS_TO_TICKS(30000); UNLOCK(); }
        }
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
}

/* A small shared timer keeps background monitoring alive without retaining a
   16 KiB TLS worker stack between requests. No network/NVS work runs here. */
static void refresh_timer(TimerHandle_t timer)
{
    (void)timer;
    TickType_t now = xTaskGetTickCount();
    LOCK();
    bool due = s_info.has_key && !s_info.busy && (int32_t)(now - s_next_refresh) >= 0;
    UNLOCK();
    if (!due) return;
    wifi_status_t wifi;
    wifi_get_status(&wifi);
    if (wifi.state == WIFI_ST_CONNECTED) (void)request(CMD_REFRESH, NULL, 0);
}

esp_err_t plan_monitor_start(void)
{
    if (s_ready) return ESP_OK;
    esp_err_t err = usage_store_init();
    if (err != ESP_OK) return err;
    char key[USAGE_API_KEY_MAX + 1] = {0};
    s_info.has_key = usage_store_get_key(PLAN_ID_OPENCODE_GO, key, sizeof(key)) == ESP_OK;
    if (s_info.has_key) usage_store_mask_key(key, s_info.key_mask, sizeof(s_info.key_mask));
    plan_monitor_secure_zero(key, sizeof(key));
    s_info.has_snapshot = s_info.has_key && usage_store_load_cache(PLAN_ID_OPENCODE_GO, &s_info.snapshot,
                                                &s_info.fetched_unix) == ESP_OK;
    s_info.result = s_info.has_key ? OPENCODE_GO_HTTP : OPENCODE_GO_NO_KEY;
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;
    s_timer = xTimerCreate("usage_schedule", pdMS_TO_TICKS(1000), pdTRUE, NULL, refresh_timer);
    if (!s_timer) { vSemaphoreDelete(s_lock); s_lock = NULL; return ESP_ERR_NO_MEM; }
    s_ready = true;
    if (xTimerStart(s_timer, 0) != pdPASS) {
        s_ready = false;
        xTimerDelete(s_timer, portMAX_DELAY); s_timer = NULL;
        vSemaphoreDelete(s_lock); s_lock = NULL;
        return ESP_ERR_NO_MEM;
    }
    wifi_plan_key_register(portal_key);
    return ESP_OK;
}
