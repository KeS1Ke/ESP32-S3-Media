/* ESP32-BOX3 plan monitor — OpenCode Go usage client + NVS store (first plan).
 * HTTP GET /zen/go/v1/usage + JSON parse + per-plan API key / cache in NVS.
 * UI pages / paired phone configuration / menu icons live elsewhere. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif

#define PLAN_ID_OPENCODE_GO   "opencode_go"
#define USAGE_RESETS_AT_MAX   40   /* ISO-8601 from API, excl. NUL */

/* Pasted keys are 8..256 bytes. */
#define USAGE_API_KEY_MIN     8
#define USAGE_API_KEY_MAX     256
/* "••••" (12 UTF-8 bytes) + 4 tail chars + NUL */
#define USAGE_KEY_MASK_MAX    17

typedef enum {
    USAGE_WIN_OK = 0,
    USAGE_WIN_RATE_LIMITED,
    USAGE_WIN_UNKNOWN
} usage_win_status_t;

typedef struct {
    usage_win_status_t status;
    int  percent;                      /* used %, 0..100 (API floored) */
    char resets_at[USAGE_RESETS_AT_MAX + 1];  /* "" if missing */
} usage_window_t;

typedef struct {
    usage_window_t rolling;            /* ~5 h */
    usage_window_t weekly;
    usage_window_t monthly;
} usage_snapshot_t;

/* Map fetch outcome for UI (esp_err_t carries detail). */
typedef enum {
    OPENCODE_GO_OK = 0,
    OPENCODE_GO_NO_KEY,                /* empty / NULL key — no HTTP */
    OPENCODE_GO_AUTH,                  /* HTTP 401 */
    OPENCODE_GO_FORBIDDEN,             /* HTTP 403 (e.g. no Go entitlement) */
    OPENCODE_GO_HTTP,                  /* TLS / timeout / 4xx/5xx other */
    OPENCODE_GO_PARSE                  /* body missing usage windows */
} opencode_go_result_t;

/* Wipe sensitive buffers (volatile byte loop). Use after usage_store_get_key. */
void plan_monitor_secure_zero(void *p, size_t n);

/* Parse a /usage JSON body (host-testable). Does not log. */
esp_err_t opencode_go_parse_body(const char *json, size_t len, usage_snapshot_t *out);

/* HTTPS GET https://opencode.ai/zen/go/v1/usage with Bearer <api_key>.
 * Caller ensures STA is up. api_key is borrowed for the call only; local
 * copies are wiped; never written to logs. timeout_ms <=0 → Kconfig default.
 * On success fills *out and returns ESP_OK; otherwise ESP_ERR_* and *result
 * (if non-NULL) explains Auth / Forbidden / HTTP / Parse / No key.
 * opencode_go_abort_fetch() makes an in-flight call return so a newer key
 * can be stored without waiting out the HTTPS timeout. */
esp_err_t opencode_go_fetch(const char *api_key, usage_snapshot_t *out,
                            int timeout_ms, opencode_go_result_t *result);
void opencode_go_abort_fetch(void);
void opencode_go_fetch_begin(void);

/* ---------- NVS store (namespace "box3_pm", keys k_<plan_id> / c_<plan_id>) ----------
 * Independent from Wi-Fi (box3_wifi) and settings (box3_set). Never logs full keys.
 * get_key returns a caller-owned copy — wipe with plan_monitor_secure_zero after use.
 *
 * Writes are owned by the plan worker; callers use the asynchronous API below. */

esp_err_t usage_store_init(void);

/* Copy key into out (cap includes NUL). ESP_ERR_NOT_FOUND if missing/empty.
 * On success logs only plan_id + length — never the secret. */
esp_err_t usage_store_get_key(const char *plan_id, char *out, size_t cap);

/* len is the key byte length (no NUL). Rejects len outside [MIN,MAX] or embedded NUL.
 * Replaces the key already stored for this plan_id. */
esp_err_t usage_store_set_key(const char *plan_id, const char *key, size_t len);

esp_err_t usage_store_clear_key(const char *plan_id);

/* UI-safe mask: "••••" + last 4 chars when key length >= 4, else "••••". Never logs. */
void usage_store_mask_key(const char *key, char *out, size_t cap);

/* Optional last-good usage snapshot (offline UI). fetched_unix may be 0. */
esp_err_t usage_store_save_cache(const char *plan_id, const usage_snapshot_t *snap,
                                 int64_t fetched_unix);
esp_err_t usage_store_load_cache(const char *plan_id, usage_snapshot_t *out,
                                 int64_t *fetched_unix);
esp_err_t usage_store_clear_cache(const char *plan_id);

/* UI-safe asynchronous API. Call start once during main initialization.
   Key commands copy/wipe input; the worker alone owns HTTP and NVS writes.
   New requests invalidate late results; widgets are never touched by workers. */
typedef struct {
    usage_snapshot_t snapshot;
    bool has_snapshot, has_key, busy;
    bool key_pending;                 /* Accepted key write not yet completed. */
    esp_err_t key_error;               /* NVS write result, separate from HTTPS. */
    opencode_go_result_t result;
    uint32_t seq;
    int64_t fetched_unix;
    char key_mask[USAGE_KEY_MASK_MAX];
} plan_monitor_info_t;
esp_err_t plan_monitor_start(void);
esp_err_t plan_monitor_refresh(void);
esp_err_t plan_monitor_set_key(const char *key, size_t length);
esp_err_t plan_monitor_clear_key(void);
void plan_monitor_info(plan_monitor_info_t *out);

#ifdef __cplusplus
}
#endif
