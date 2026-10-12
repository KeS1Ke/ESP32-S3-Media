/* ESP32-BOX3 plan monitor — OpenCode Go usage client (first plan backend).
 * HTTP GET /zen/go/v1/usage + JSON parse. Key storage / UI / portal are elsewhere. */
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

/* Parse a /usage JSON body (host-testable). Does not log. */
esp_err_t opencode_go_parse_body(const char *json, size_t len, usage_snapshot_t *out);

/* HTTPS GET https://opencode.ai/zen/go/v1/usage with Bearer <api_key>.
 * Caller ensures STA is up. api_key is borrowed for the call only; local
 * copies are wiped; never written to logs. timeout_ms <=0 → Kconfig default.
 * On success fills *out and returns ESP_OK; otherwise ESP_ERR_* and *result
 * (if non-NULL) explains Auth / Forbidden / HTTP / Parse / No key. */
esp_err_t opencode_go_fetch(const char *api_key, usage_snapshot_t *out,
                            int timeout_ms, opencode_go_result_t *result);

#ifdef __cplusplus
}
#endif
