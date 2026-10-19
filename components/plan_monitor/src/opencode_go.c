/* OpenCode Go usage: HTTPS GET + Bearer. Never logs the key or Authorization. */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "plan_monitor.h"

static const char *TAG = "opencode_go";
static volatile bool s_abort_fetch;

void opencode_go_abort_fetch(void) { s_abort_fetch = true; }
void opencode_go_fetch_begin(void) { s_abort_fetch = false; }

#ifndef CONFIG_PLAN_MONITOR_OPENCODE_TIMEOUT_MS
#define CONFIG_PLAN_MONITOR_OPENCODE_TIMEOUT_MS 15000
#endif

#define OPENCODE_GO_USAGE_URL "https://opencode.ai/zen/go/v1/usage"
#define RESP_CAP (8 * 1024)
#define AUTH_CAP 320   /* "Bearer " + key; keys are typically << 256 */

typedef struct {
    char  *buf;
    size_t cap;
    size_t len;
} resp_acc_t;

static esp_err_t http_event(esp_http_client_event_t *e)
{
    if (s_abort_fetch) return ESP_FAIL;
    if (e->event_id != HTTP_EVENT_ON_DATA || !e->user_data) return ESP_OK;
    resp_acc_t *a = (resp_acc_t *)e->user_data;
    if (e->data_len <= 0 || !e->data) return ESP_OK;
    if (a->len + (size_t)e->data_len > a->cap) return ESP_ERR_NO_MEM;
    memcpy(a->buf + a->len, e->data, (size_t)e->data_len);
    a->len += (size_t)e->data_len;
    return ESP_OK;
}

esp_err_t opencode_go_fetch(const char *api_key, usage_snapshot_t *out,
                            int timeout_ms, opencode_go_result_t *result)
{
    if (result) *result = OPENCODE_GO_HTTP;
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));

    if (!api_key || api_key[0] == '\0') {
        if (result) *result = OPENCODE_GO_NO_KEY;
        return ESP_ERR_INVALID_STATE;
    }

    size_t klen = strnlen(api_key, AUTH_CAP);
    if (klen == 0 || klen >= AUTH_CAP - 8) {
        if (result) *result = OPENCODE_GO_NO_KEY;
        return ESP_ERR_INVALID_ARG;
    }

    if (timeout_ms <= 0) timeout_ms = CONFIG_PLAN_MONITOR_OPENCODE_TIMEOUT_MS;

    char *resp = (char *)calloc(1, RESP_CAP + 1);
    if (!resp) return ESP_ERR_NO_MEM;
    resp_acc_t acc = { .buf = resp, .cap = RESP_CAP, .len = 0 };

    char auth[AUTH_CAP];
    int n = snprintf(auth, sizeof(auth), "Bearer %s", api_key);
    if (n <= 0 || (size_t)n >= sizeof(auth)) {
        plan_monitor_secure_zero(auth, sizeof(auth));
        free(resp);
        if (result) *result = OPENCODE_GO_NO_KEY;
        return ESP_ERR_INVALID_ARG;
    }

    /* Try IPv4, then IPv6. AF_UNSPEC can stall on a dead AAAA; pinning one
     * family fails fast when that family has no route. Only a connect failure
     * advances to the other family. */
    static const esp_http_client_addr_type_t k_fam[] = {
        HTTP_ADDR_TYPE_INET, HTTP_ADDR_TYPE_INET6,
    };
    static const char *const k_fam_name[] = { "ipv4", "ipv6" };
    esp_http_client_config_t cfg = {
        .url = OPENCODE_GO_USAGE_URL,
        .method = HTTP_METHOD_GET,
        .timeout_ms = timeout_ms,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = http_event,
        .user_data = &acc,
        .keep_alive_enable = false,
    };
    esp_err_t err = ESP_FAIL;
    int status = 0;
    for (size_t i = 0; i < 2; i++) {
        acc.len = 0;
        if (s_abort_fetch) { err = ESP_ERR_INVALID_STATE; break; }
        cfg.addr_type = k_fam[i];
        esp_http_client_handle_t cli = esp_http_client_init(&cfg);
        if (!cli) { err = ESP_ERR_NO_MEM; break; }
        esp_http_client_set_header(cli, "Authorization", auth);
        esp_http_client_set_header(cli, "Accept", "application/json");
        esp_http_client_set_header(cli, "Accept-Encoding", "identity");
        err = esp_http_client_perform(cli);
        status = esp_http_client_get_status_code(cli);
        esp_http_client_cleanup(cli);
        if (err == ESP_OK) break;
        ESP_LOGW(TAG, "plan=opencode_go %s fail err=%s", k_fam_name[i], esp_err_to_name(err));
        if (s_abort_fetch || err != ESP_ERR_HTTP_CONNECT) break;
    }
    plan_monitor_secure_zero(auth, sizeof(auth));

    /* IDF can report ESP_ERR_NOT_SUPPORTED for a 401 without a supported
       WWW-Authenticate challenge. The received status still identifies an
       authentication failure; do not hide it as a network outage. */
    if (status == 401) {
        ESP_LOGW(TAG, "plan=opencode_go auth_failed http=401");
        free(resp);
        if (result) *result = OPENCODE_GO_AUTH;
        return ESP_ERR_INVALID_STATE;
    }
    if (status == 403) {
        ESP_LOGW(TAG, "plan=opencode_go forbidden http=403");
        free(resp);
        if (result) *result = OPENCODE_GO_FORBIDDEN;
        return ESP_FAIL;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "plan=opencode_go fetch fail err=%s", esp_err_to_name(err));
        free(resp);
        if (result) *result = OPENCODE_GO_HTTP;
        return err;
    }
    if (status < 200 || status >= 300) {
        ESP_LOGW(TAG, "plan=opencode_go fetch fail http=%d", status);
        free(resp);
        if (result) *result = OPENCODE_GO_HTTP;
        return ESP_FAIL;
    }

    resp[acc.len] = '\0';
    err = opencode_go_parse_body(resp, acc.len, out);
    /* Drop body before returning (may contain account meta; never log it). */
    plan_monitor_secure_zero(resp, RESP_CAP + 1);
    free(resp);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "plan=opencode_go parse_failed");
        if (result) *result = OPENCODE_GO_PARSE;
        return err;
    }

    ESP_LOGI(TAG, "plan=opencode_go fetch ok rolling=%d weekly=%d monthly=%d",
             out->rolling.percent, out->weekly.percent, out->monthly.percent);
    if (result) *result = OPENCODE_GO_OK;
    return ESP_OK;
}
