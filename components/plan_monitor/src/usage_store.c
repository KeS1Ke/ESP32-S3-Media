/* NVS key + usage cache for plan_monitor (namespace "box3_pm").
 * Keys are never logged in full. Callers of usage_store_get_key() must
 * plan_monitor_secure_zero() the buffer after use.
 *
 * TODO(wifi SoftAP / captive): when feat/wifi is available on this tip, the
 * portal HTML should gain a single password field that POSTs into
 * usage_store_set_key(plan_id, …) then wipes the body. Prefer that channel
 * over any on-device keyboard; until Wi-Fi lands, only this NVS API exists. */
#include "plan_monitor.h"

#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "usage_store";
#define NS "box3_pm"
#define KEY_PREFIX "k_"
#define CACHE_PREFIX "c_"
#define CACHE_VERSION 1

static bool s_ready;

typedef struct __attribute__((packed)) {
    uint8_t version;
    uint8_t rolling_status;
    uint8_t weekly_status;
    uint8_t monthly_status;
    int32_t rolling_pct;
    int32_t weekly_pct;
    int32_t monthly_pct;
    char rolling_resets[USAGE_RESETS_AT_MAX + 1];
    char weekly_resets[USAGE_RESETS_AT_MAX + 1];
    char monthly_resets[USAGE_RESETS_AT_MAX + 1];
    int64_t fetched_unix;
} usage_cache_blob_t;

esp_err_t usage_store_init(void)
{
    if (s_ready) return ESP_OK;
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS %s, erasing", esp_err_to_name(err));
        err = nvs_flash_erase();
        if (err == ESP_OK) err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs init failed: %s", esp_err_to_name(err));
        return err;
    }
    s_ready = true;
    return ESP_OK;
}

/* NVS key names are max 15 chars. Prefix + plan_id must fit. */
static esp_err_t nvs_key_for(const char *plan_id, const char *prefix, char out[16])
{
    if (!plan_id || !plan_id[0] || !prefix) return ESP_ERR_INVALID_ARG;
    const size_t pl = strlen(prefix);
    const size_t idl = strlen(plan_id);
    if (pl + idl > 15) return ESP_ERR_INVALID_ARG;
    memcpy(out, prefix, pl);
    memcpy(out + pl, plan_id, idl);
    out[pl + idl] = '\0';
    return ESP_OK;
}

static bool key_len_ok(size_t len)
{
    return len >= USAGE_API_KEY_MIN && len <= USAGE_API_KEY_MAX;
}

bool usage_store_has_key(const char *plan_id)
{
    char nk[16];
    if (nvs_key_for(plan_id, KEY_PREFIX, nk) != ESP_OK) return false;
    if (usage_store_init() != ESP_OK) return false;

    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return false;

    size_t need = 0;
    esp_err_t err = nvs_get_str(h, nk, NULL, &need);
    nvs_close(h);
    /* need includes NUL; reject empty string. */
    return err == ESP_OK && need > 1;
}

esp_err_t usage_store_get_key(const char *plan_id, char *out, size_t cap)
{
    if (!out || cap == 0) return ESP_ERR_INVALID_ARG;
    out[0] = '\0';

    char nk[16];
    esp_err_t err = nvs_key_for(plan_id, KEY_PREFIX, nk);
    if (err != ESP_OK) return err;

    err = usage_store_init();
    if (err != ESP_OK) return err;

    nvs_handle_t h;
    err = nvs_open(NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_ERR_NOT_FOUND;
    if (err != ESP_OK) return err;

    size_t need = cap;
    err = nvs_get_str(h, nk, out, &need);
    nvs_close(h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        out[0] = '\0';
        return ESP_ERR_NOT_FOUND;
    }
    if (err != ESP_OK) {
        plan_monitor_secure_zero(out, cap);
        return err;
    }
    if (out[0] == '\0') {
        plan_monitor_secure_zero(out, cap);
        return ESP_ERR_NOT_FOUND;
    }
    /* Do not log the key — only plan_id and that a copy was returned. */
    ESP_LOGI(TAG, "plan=%s key loaded (len=%u)", plan_id, (unsigned)strlen(out));
    return ESP_OK;
}

esp_err_t usage_store_set_key(const char *plan_id, const char *key, size_t len)
{
    if (!key) return ESP_ERR_INVALID_ARG;
    if (!key_len_ok(len)) return ESP_ERR_INVALID_SIZE;
    /* Reject embedded NUL in the declared length. */
    if (memchr(key, '\0', len)) return ESP_ERR_INVALID_ARG;

    char nk[16];
    esp_err_t err = nvs_key_for(plan_id, KEY_PREFIX, nk);
    if (err != ESP_OK) return err;

    err = usage_store_init();
    if (err != ESP_OK) return err;

    /* NVS wants a C string; copy then wipe. */
    if (len > USAGE_API_KEY_MAX) return ESP_ERR_INVALID_SIZE;
    char tmp[USAGE_API_KEY_MAX + 1];
    memcpy(tmp, key, len);
    tmp[len] = '\0';

    nvs_handle_t h;
    err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        plan_monitor_secure_zero(tmp, sizeof(tmp));
        return err;
    }
    err = nvs_set_str(h, nk, tmp);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    plan_monitor_secure_zero(tmp, sizeof(tmp));

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "plan=%s set_key failed: %s", plan_id, esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "plan=%s key stored (len=%u)", plan_id, (unsigned)len);
    return ESP_OK;
}

esp_err_t usage_store_clear_key(const char *plan_id)
{
    char nk[16];
    esp_err_t err = nvs_key_for(plan_id, KEY_PREFIX, nk);
    if (err != ESP_OK) return err;

    err = usage_store_init();
    if (err != ESP_OK) return err;

    nvs_handle_t h;
    err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;

    err = nvs_erase_key(h, nk);
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "plan=%s clear_key failed: %s", plan_id, esp_err_to_name(err));
        return err;
    }
    /* Design §5.1: Clear key also drops that plan's cached usage snapshot. */
    (void)usage_store_clear_cache(plan_id);
    ESP_LOGI(TAG, "plan=%s key cleared", plan_id);
    return ESP_OK;
}

void usage_store_mask_key(const char *key, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (cap < 2) return;

    /* UTF-8 bullet U+2022 × 4, then optional last 4 ASCII of key. */
    static const char bullets[] = "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2";
    const size_t blen = sizeof(bullets) - 1; /* 12 */

    size_t klen = (key && key[0]) ? strlen(key) : 0;
    if (klen >= 4 && cap > blen + 4) {
        memcpy(out, bullets, blen);
        memcpy(out + blen, key + (klen - 4), 4);
        out[blen + 4] = '\0';
    } else if (cap > blen) {
        memcpy(out, bullets, blen);
        out[blen] = '\0';
    } else {
        /* Fallback ASCII if the buffer is tiny. */
        const char *fb = "****";
        size_t n = (cap - 1 < 4) ? (cap - 1) : 4;
        memcpy(out, fb, n);
        out[n] = '\0';
    }
}

esp_err_t usage_store_save_cache(const char *plan_id, const usage_snapshot_t *snap,
                                 int64_t fetched_unix)
{
    if (!snap) return ESP_ERR_INVALID_ARG;

    char nk[16];
    esp_err_t err = nvs_key_for(plan_id, CACHE_PREFIX, nk);
    if (err != ESP_OK) return err;

    err = usage_store_init();
    if (err != ESP_OK) return err;

    usage_cache_blob_t blob;
    memset(&blob, 0, sizeof(blob));
    blob.version = CACHE_VERSION;
    blob.rolling_status = (uint8_t)snap->rolling.status;
    blob.weekly_status = (uint8_t)snap->weekly.status;
    blob.monthly_status = (uint8_t)snap->monthly.status;
    blob.rolling_pct = snap->rolling.percent;
    blob.weekly_pct = snap->weekly.percent;
    blob.monthly_pct = snap->monthly.percent;
    strncpy(blob.rolling_resets, snap->rolling.resets_at, USAGE_RESETS_AT_MAX);
    strncpy(blob.weekly_resets, snap->weekly.resets_at, USAGE_RESETS_AT_MAX);
    strncpy(blob.monthly_resets, snap->monthly.resets_at, USAGE_RESETS_AT_MAX);
    blob.fetched_unix = fetched_unix;

    nvs_handle_t h;
    err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(h, nk, &blob, sizeof(blob));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "plan=%s save_cache failed: %s", plan_id, esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "plan=%s cache saved rolling=%d weekly=%d monthly=%d",
             plan_id, snap->rolling.percent, snap->weekly.percent, snap->monthly.percent);
    return ESP_OK;
}

esp_err_t usage_store_load_cache(const char *plan_id, usage_snapshot_t *out,
                                 int64_t *fetched_unix)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (fetched_unix) *fetched_unix = 0;

    char nk[16];
    esp_err_t err = nvs_key_for(plan_id, CACHE_PREFIX, nk);
    if (err != ESP_OK) return err;

    err = usage_store_init();
    if (err != ESP_OK) return err;

    nvs_handle_t h;
    err = nvs_open(NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_ERR_NOT_FOUND;
    if (err != ESP_OK) return err;

    usage_cache_blob_t blob;
    size_t sz = sizeof(blob);
    err = nvs_get_blob(h, nk, &blob, &sz);
    nvs_close(h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_ERR_NOT_FOUND;
    if (err != ESP_OK) return err;
    if (sz < sizeof(blob) || blob.version != CACHE_VERSION) return ESP_ERR_INVALID_RESPONSE;  /* bad/unknown cache blob version */

    out->rolling.status = (usage_win_status_t)blob.rolling_status;
    out->weekly.status = (usage_win_status_t)blob.weekly_status;
    out->monthly.status = (usage_win_status_t)blob.monthly_status;
    out->rolling.percent = blob.rolling_pct;
    out->weekly.percent = blob.weekly_pct;
    out->monthly.percent = blob.monthly_pct;
    strncpy(out->rolling.resets_at, blob.rolling_resets, USAGE_RESETS_AT_MAX);
    strncpy(out->weekly.resets_at, blob.weekly_resets, USAGE_RESETS_AT_MAX);
    strncpy(out->monthly.resets_at, blob.monthly_resets, USAGE_RESETS_AT_MAX);
    out->rolling.resets_at[USAGE_RESETS_AT_MAX] = '\0';
    out->weekly.resets_at[USAGE_RESETS_AT_MAX] = '\0';
    out->monthly.resets_at[USAGE_RESETS_AT_MAX] = '\0';
    if (fetched_unix) *fetched_unix = blob.fetched_unix;
    return ESP_OK;
}

esp_err_t usage_store_clear_cache(const char *plan_id)
{
    char nk[16];
    esp_err_t err = nvs_key_for(plan_id, CACHE_PREFIX, nk);
    if (err != ESP_OK) return err;

    err = usage_store_init();
    if (err != ESP_OK) return err;

    nvs_handle_t h;
    err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;

    err = nvs_erase_key(h, nk);
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}
