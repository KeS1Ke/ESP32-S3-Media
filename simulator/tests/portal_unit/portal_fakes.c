/* Test doubles for the captive-portal handler unit test.
 *
 * Two groups:
 *  - the ESP-IDF HTTP server surface (routes, scripted socket feed, response
 *    capture, monotonic clock) declared in shim/esp_http_server.h;
 *  - the wifi_priv.h symbols wifi_portal.c calls that are not pure-C helpers
 *    (the real wifi_util.c is compiled into this test as well).
 * Test-only: never linked into the firmware or into box3_sim.exe. */
#include <stdlib.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "wifi_priv.h"

/* ---------------- capture state ---------------- */
pu_route_t g_routes[PU_ROUTES_MAX];
int g_route_count;
httpd_err_handler_func_t g_err_handler;
httpd_config_t g_config;
int g_httpd_stopped;

char g_resp[PU_RESP_CAP];
size_t g_resp_len;
char g_resp_status[48];
char g_resp_type[64];
char g_resp_location[160];
char g_resp_cache[64];

const char *g_feed = "";
size_t g_feed_len;
size_t g_feed_pos;
size_t g_chunk_max;
int64_t g_delay_us;
int64_t g_timeout_us;
int g_stop_on_timeout;
int g_peer_mode;
int g_recv_calls;
int g_timeout_calls;
int g_timeout_limit;
int64_t g_now_us;

void pu_clock_advance_us(int64_t us) { g_now_us += us; }

int64_t esp_timer_get_time(void) { return g_now_us; }
uint32_t esp_log_timestamp(void) { return (uint32_t)(g_now_us / 1000); }

void pu_reset(void)
{
    memset(g_routes, 0, sizeof(g_routes));
    g_route_count = 0;
    g_err_handler = NULL;
    memset(&g_config, 0, sizeof(g_config));
    g_httpd_stopped = 0;
    g_resp_len = 0;
    g_resp[0] = 0;
    g_resp_status[0] = 0;
    g_resp_type[0] = 0;
    g_resp_location[0] = 0;
    g_resp_cache[0] = 0;
    g_feed = "";
    g_feed_len = 0;
    g_feed_pos = 0;
    g_chunk_max = 0;
    g_delay_us = 0;
    g_timeout_us = 0;
    g_stop_on_timeout = 0;
    g_peer_mode = 0;
    g_recv_calls = 0;
    g_timeout_calls = 0;
    g_timeout_limit = 200;   /* keep an unpatched handler's retry loop finite in a RED run */
    g_now_us = 1000;   /* a boot that is already past 0 ms, like the real device */
}

/* ESP-IDF's init_req_aux() resets status/type per request, so a handler that
 * never calls httpd_resp_set_status() still answers 200 text/plain. */
void pu_begin_response(void)
{
    g_resp_len = 0;
    g_resp[0] = 0;
    snprintf(g_resp_status, sizeof(g_resp_status), "200 OK");
    snprintf(g_resp_type, sizeof(g_resp_type), "text/plain");
    g_resp_location[0] = 0;
    g_resp_cache[0] = 0;
}

pu_route_t *pu_route(const char *uri, httpd_method_t method){
    for (int i = 0; i < g_route_count; i++)
        if (!strcmp(g_routes[i].uri, uri) && g_routes[i].method == method) return &g_routes[i];
    return NULL;
}

const char *pu_status_code(void)
{
    static char code[4];
    size_t i = 0;
    while (i < 3 && g_resp_status[i] >= '0' && g_resp_status[i] <= '9') { code[i] = g_resp_status[i]; i++; }
    code[i] = 0;
    return code;
}

/* ---------------- HTTP server doubles ---------------- */
esp_err_t httpd_start(httpd_handle_t *handle, const httpd_config_t *config)
{
    if (!handle || !config) return ESP_ERR_INVALID_ARG;
    g_config = *config;
    *handle = (httpd_handle_t)1;
    return ESP_OK;
}

esp_err_t httpd_stop(httpd_handle_t handle)
{
    (void)handle;
    g_httpd_stopped = 1;
    return ESP_OK;
}

esp_err_t httpd_register_uri_handler(httpd_handle_t handle, const httpd_uri_t *uri)
{
    (void)handle;
    if (!uri || g_route_count >= PU_ROUTES_MAX) return ESP_ERR_NO_MEM;
    g_routes[g_route_count].uri = uri->uri;
    g_routes[g_route_count].method = uri->method;
    g_routes[g_route_count].handler = uri->handler;
    g_route_count++;
    return ESP_OK;
}

esp_err_t httpd_register_err_handler(httpd_handle_t handle, httpd_err_code_t code, httpd_err_handler_func_t fn)
{
    (void)handle; (void)code;
    g_err_handler = fn;
    return ESP_OK;
}

int httpd_req_recv(httpd_req_t *req, char *buf, size_t len)
{
    (void)req;
    g_recv_calls++;
    if (g_feed_pos < g_feed_len) {
        size_t n = g_feed_len - g_feed_pos;
        if (g_chunk_max && n > g_chunk_max) n = g_chunk_max;
        if (n > len) n = len;
        memcpy(buf, g_feed + g_feed_pos, n);
        g_feed_pos += n;
        g_now_us += g_delay_us;
        return (int)n;
    }
    if (g_peer_mode == 1) return 0;                    /* FIN: peer closed */
    if (g_peer_mode == 2) return HTTPD_SOCK_ERR_FAIL;  /* socket error */
    if (g_timeout_limit && g_timeout_calls >= g_timeout_limit) {
        g_recv_calls++;
        return HTTPD_SOCK_ERR_FAIL;                    /* bound the harness itself */
    }
    g_timeout_calls++;
    g_now_us += g_timeout_us;
    if (g_stop_on_timeout) {
        g_stop_on_timeout = 0;
        wifi_portal_stop();   /* Stop/Disable/AP timer all end in this call */
    }
    return HTTPD_SOCK_ERR_TIMEOUT;
}

static int ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        int d = (unsigned char)((*a >= 'A' && *a <= 'Z') ? *a + 32 : *a)
              - (unsigned char)((*b >= 'A' && *b <= 'Z') ? *b + 32 : *b);
        if (d) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *req, const char *field, char *val, size_t val_size)
{
    if (!req || !field || !val || !val_size) return ESP_ERR_INVALID_ARG;
    if (!ci_eq(field, "Host") || !req->host) return ESP_ERR_NOT_FOUND;
    size_t n = strlen(req->host);
    if (n + 1 > val_size) return ESP_ERR_INVALID_SIZE;   /* header longer than the caller's buffer */
    memcpy(val, req->host, n + 1);
    return ESP_OK;
}

static void resp_append(const char *p, size_t n)
{
    if (g_resp_len + n >= PU_RESP_CAP) n = (g_resp_len < PU_RESP_CAP - 1) ? PU_RESP_CAP - 1 - g_resp_len : 0;
    memcpy(g_resp + g_resp_len, p, n);
    g_resp_len += n;
    g_resp[g_resp_len] = 0;
}

esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status)
{
    (void)req;
    snprintf(g_resp_status, sizeof(g_resp_status), "%s", status);
    return ESP_OK;
}

esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type)
{
    (void)req;
    snprintf(g_resp_type, sizeof(g_resp_type), "%s", type);
    return ESP_OK;
}

esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *field, const char *value)
{
    (void)req;
    if (field && value && ci_eq(field, "Location")) snprintf(g_resp_location, sizeof(g_resp_location), "%s", value);
    else if (field && value && ci_eq(field, "Cache-Control")) snprintf(g_resp_cache, sizeof(g_resp_cache), "%s", value);
    return ESP_OK;
}

esp_err_t httpd_resp_send(httpd_req_t *req, const char *buf, ssize_t buf_len)
{
    (void)req;
    if (!buf) return ESP_OK;
    resp_append(buf, buf_len < 0 ? strlen(buf) : (size_t)buf_len);
    return ESP_OK;
}

esp_err_t httpd_resp_sendstr(httpd_req_t *req, const char *str)
{
    return httpd_resp_send(req, str, str ? (ssize_t)strlen(str) : 0);
}

esp_err_t httpd_resp_send_chunk(httpd_req_t *req, const char *buf, ssize_t buf_len)
{
    if (!buf) return ESP_OK;   /* NULL terminates the chunked body */
    return httpd_resp_send(req, buf, buf_len);
}

esp_err_t httpd_resp_sendstr_chunk(httpd_req_t *req, const char *str)
{
    if (!str) return ESP_OK;
    return httpd_resp_send(req, str, (ssize_t)strlen(str));
}

/* ---------------- wifi_priv.h doubles ---------------- */
static char f_token[WIFI_PROV_TOKEN_LEN + 1] = "0123456789abcdef0123456789abcdef";
static wifi_ap_t f_aps[8];
static int f_ap_count;
static wifi_prov_status_t f_prov;
static wifi_status_t f_sta;
static uint8_t f_reason;
static bool f_scan_kicked;

int g_submit_calls;
char g_submit_ssid[WIFI_SSID_MAX + 1];
char g_submit_pass[WIFI_PASS_MAX + 1];
int g_bad_submits;

void pu_set_token(const char *tok) { snprintf(f_token, sizeof(f_token), "%s", tok); }
const char *pu_get_token(void) { return f_token; }
void pu_set_aps(const char *const *ssids, const int *rssi, int n);
void pu_set_prov(const wifi_prov_status_t *st) { f_prov = *st; }
void pu_set_sta(const wifi_status_t *st) { f_sta = *st; }
void pu_set_reason(uint8_t r) { f_reason = r; }

void wifi_prov_token_copy(char out[WIFI_PROV_TOKEN_LEN + 1])
{
    snprintf(out, WIFI_PROV_TOKEN_LEN + 1, "%s", f_token);
}

/* The plan-key worker entry point is the one boundary the portal unit test
 * does not compile (it belongs to plan_monitor); it is faked so the real
 * wifi_plan_portal.c session check runs against a recorder. */
int g_plan_key_calls;
esp_err_t wifi_plan_key_handle(const char *action, const char *plan, const char *key,
                               size_t length, char *mask, size_t cap, bool *has_key)
{
    (void)action; (void)plan; (void)key; (void)length;
    g_plan_key_calls++;
    if (has_key) *has_key = false;
    if (cap) mask[0] = 0;
    return ESP_OK;
}

bool wifi_prov_check_token(const char *tok)
{
    return f_prov.state != WIFI_PROV_OFF && tok && wifi_ct_streq(tok, f_token, WIFI_PROV_TOKEN_LEN);
}

esp_err_t wifi_prov_submit(const char *ssid, const char *pass)
{
    g_submit_calls++;
    snprintf(g_submit_ssid, sizeof(g_submit_ssid), "%s", ssid);
    snprintf(g_submit_pass, sizeof(g_submit_pass), "%s", pass);
    return ESP_OK;
}

void wifi_prov_note_bad_submit(void) { g_bad_submits++; }
void wifi_prov_get_status(wifi_prov_status_t *out) { if (out) *out = f_prov; }
void wifi_get_status(wifi_status_t *out) { if (out) *out = f_sta; }
uint8_t wifi_priv_last_reason(void) { return f_reason; }

esp_err_t wifi_scan_start(void) { f_scan_kicked = true; return ESP_OK; }
int wifi_scan_results(wifi_ap_t *out, int max)
{
    int n = f_ap_count < max ? f_ap_count : max;
    for (int i = 0; i < n; i++) out[i] = f_aps[i];
    return n;
}
bool pu_scan_kicked(void) { return f_scan_kicked; }
void pu_clear_scan_kicked(void) { f_scan_kicked = false; }

void pu_set_aps(const char *const *ssids, const int *rssi, int n)
{
    if (n > 8) n = 8;
    for (int i = 0; i < n; i++) {
        snprintf(f_aps[i].ssid, sizeof(f_aps[i].ssid), "%s", ssids[i]);
        f_aps[i].rssi = (int8_t)rssi[i];
        f_aps[i].secure = 1;
    }
    f_ap_count = n;
}

void pu_reset_wifi_doubles(void)
{
    snprintf(f_token, sizeof(f_token), "0123456789abcdef0123456789abcdef");
    f_ap_count = 0;
    memset(&f_prov, 0, sizeof(f_prov));
    f_prov.state = WIFI_PROV_WAITING;
    memset(&f_sta, 0, sizeof(f_sta));
    f_reason = 0;
    f_scan_kicked = false;
    g_submit_calls = 0;
    g_submit_ssid[0] = 0;
    g_submit_pass[0] = 0;
    g_bad_submits = 0;
}
