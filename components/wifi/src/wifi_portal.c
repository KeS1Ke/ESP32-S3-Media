/* Captive portal HTTP server (design v2 §3, §4). Port 80, 4 sockets.
 * Page: components/wifi/web/portal.html, embedded as text; every "{{TOKEN}}"
 * in it is replaced by the session token when served. The token is also
 * returned by GET /scan. */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "sdkconfig.h"
#include "wifi_priv.h"

static const char *TAG = "wifi_portal";
static httpd_handle_t s_srv;

#ifdef WIFI_PORTAL_HAVE_PAGE
extern const char portal_html_start[] asm("_binary_portal_html_start");
extern const char portal_html_end[]   asm("_binary_portal_html_end");
#endif

#define BODY_MAX    256
#define SCAN_TTL_MS 10000
#define TOKEN_TAG   "{{TOKEN}}"

/* Body receive is bounded (R1): one cumulative budget for the whole body,
 * measured on the monotonic clock from the first read, plus a finite per-read
 * wait. A client that declares a Content-Length and then stalls must not hold
 * the handler open, because httpd_stop() waits for the handler to return. */
#define BODY_BUDGET_MS 5000
#define BODY_WAIT_S    1

static int64_t s_last_scan_ms = -SCAN_TTL_MS;

static esp_err_t redirect_root(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://" WIFI_PROV_AP_IP "/");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, NULL, 0);
}

static bool host_ok(httpd_req_t *req)
{
    char host[48];
    if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK) return false;
    return !strcmp(host, WIFI_PROV_AP_IP) || !strcmp(host, WIFI_PROV_AP_IP ":80");
}

static esp_err_t send_status(httpd_req_t *req, const char *status, const char *msg)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, msg);
}

static esp_err_t h_root(httpd_req_t *req)
{
    if (!host_ok(req)) return redirect_root(req);
#ifdef WIFI_PORTAL_HAVE_PAGE
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const char *p = portal_html_start;
    const char *end = portal_html_end - 1;           /* EMBED_TXTFILES appends NUL */
    const size_t tl = sizeof(TOKEN_TAG) - 1;
    char token[WIFI_PROV_TOKEN_LEN + 1];
    wifi_prov_token_copy(token);                     /* one snapshot for the whole page */
    while (p < end) {
        const char *hit = NULL;
        for (const char *s = p; s + tl <= end; s++)
            if (*s == '{' && !memcmp(s, TOKEN_TAG, tl)) { hit = s; break; }
        const char *stop = hit ? hit : end;
        if (stop > p && httpd_resp_send_chunk(req, p, stop - p) != ESP_OK) return ESP_FAIL;
        if (!hit) break;
        if (httpd_resp_send_chunk(req, token, WIFI_PROV_TOKEN_LEN) != ESP_OK) return ESP_FAIL;
        p = hit + tl;
    }
    return httpd_resp_send_chunk(req, NULL, 0);
#else
    return send_status(req, "503 Service Unavailable", "portal page not built (web/portal.html missing)");
#endif
}

static esp_err_t h_probe(httpd_req_t *req) { return redirect_root(req); }

static esp_err_t h_404(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    return redirect_root(req);
}

static esp_err_t h_scan(httpd_req_t *req)
{
    /* Same Host gate as the rest of the GET portal (R3): neither the scan list
     * nor the session token is produced for a request that fails it. */
    if (!host_ok(req)) return redirect_root(req);
    int64_t t = esp_log_timestamp();
    if (t - s_last_scan_ms >= SCAN_TTL_MS) {
        if (wifi_scan_start() == ESP_OK) s_last_scan_ms = t;
    }
    static wifi_ap_t aps[CONFIG_WIFI_MAX_SCAN];
    int n = wifi_scan_results(aps, CONFIG_WIFI_MAX_SCAN);
    char token[WIFI_PROV_TOKEN_LEN + 1];
    wifi_prov_token_copy(token);                     /* one snapshot for the response (R5) */
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr_chunk(req, "{\"aps\":[");
    /* A 32-byte SSID can expand to six JSON bytes per input byte. */
    char line[256], esc[193];
    for (int i = 0; i < n; i++) {
        wifi_json_escape(aps[i].ssid, esc, sizeof(esc));
        snprintf(line, sizeof(line), "%s{\"ssid\":\"%s\",\"rssi\":%d,\"secure\":%u}",
                 i ? "," : "", esc, aps[i].rssi, aps[i].secure);
        httpd_resp_sendstr_chunk(req, line);
    }
    snprintf(line, sizeof(line), "],\"token\":\"%s\"}", token);
    httpd_resp_sendstr_chunk(req, line);
    return httpd_resp_sendstr_chunk(req, NULL);
}

static const char *reason_str(uint8_t r)
{
    switch (r) {
    case 0: return "";
    case WIFI_REASON_NO_AP_FOUND: return "no_ap";
    case WIFI_REASON_AUTH_FAIL: case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT: case WIFI_REASON_MIC_FAILURE: return "auth";
    default: return "other";
    }
}

static esp_err_t h_status(httpd_req_t *req)
{
    wifi_prov_status_t ps;
    wifi_status_t ws;
    wifi_prov_get_status(&ps);
    wifi_get_status(&ws);
    const char *st = "waiting", *reason = "";
    char ip[16] = "";
    switch (ps.state) {
    case WIFI_PROV_CONNECTING: st = "connecting"; break;
    case WIFI_PROV_DONE:
        st = "connected";
        snprintf(ip, sizeof(ip), "%u.%u.%u.%u", (unsigned)(ws.ip & 0xff), (unsigned)((ws.ip >> 8) & 0xff),
                 (unsigned)((ws.ip >> 16) & 0xff), (unsigned)(ws.ip >> 24));
        break;
    case WIFI_PROV_FAILED: {
        st = "failed";
        uint8_t r = wifi_priv_last_reason();
        reason = r ? reason_str(r) : "timeout";
        break;
    }
    default: break;
    }
    char out[128];
    snprintf(out, sizeof(out), "{\"state\":\"%s\",\"ip\":\"%s\",\"reason\":\"%s\"}", st, ip, reason);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, out);
}

/* One cumulative budget for every body reader. A finished body is accepted
 * even when the last byte lands on the deadline; a timeout does not restart it. */
typedef enum { BODY_OK, BODY_TIMEOUT, BODY_GONE } body_rx_t;

static body_rx_t recv_body(httpd_req_t *req, char *body, size_t cap, size_t *got_out)
{
    size_t got = 0;
    const size_t need = req->content_len;
    const int64_t deadline_us = esp_timer_get_time() + (int64_t)BODY_BUDGET_MS * 1000;
    while (got < need) {
        if (esp_timer_get_time() >= deadline_us) {
            wifi_secure_zero(body, cap);
            *got_out = got;
            return BODY_TIMEOUT;
        }
        int r = httpd_req_recv(req, body + got, need - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (r <= 0) {
            wifi_secure_zero(body, cap);
            *got_out = got;
            return BODY_GONE;
        }
        got += (size_t)r;
    }
    *got_out = got;
    return BODY_OK;
}

static esp_err_t h_connect(httpd_req_t *req)
{
    if (!host_ok(req)) return send_status(req, "403 Forbidden", "bad host");
    if (req->content_len == 0)
        return send_status(req, "400 Bad Request", "empty body");
    if (req->content_len > BODY_MAX)
        return send_status(req, "413 Payload Too Large", "body too large");
    char body[BODY_MAX + 1];
    size_t got = 0;
    body_rx_t rx = recv_body(req, body, sizeof(body), &got);
    if (rx == BODY_GONE) {
        /* Peer gone: no response to send. Returning ESP_OK lets
         * httpd_req_delete() purge the rest and then close the socket. */
        ESP_LOGW(TAG, "POST /connect: read failed after %u/%u body bytes",
                 (unsigned)got, (unsigned)req->content_len);
        return ESP_OK;
    }
    if (rx != BODY_OK) {
        ESP_LOGW(TAG, "POST /connect: body timeout (%u/%u bytes, budget %d ms)",
                 (unsigned)got, (unsigned)req->content_len, BODY_BUDGET_MS);
        return send_status(req, "408 Request Timeout", "body timeout");
    }
    body[got] = '\0';

    char tok[WIFI_PROV_TOKEN_LEN + 2], ssid[WIFI_SSID_MAX + 1], pass[WIFI_PASS_MAX + 1];
    int tl = wifi_form_get(body, got, "token", tok, sizeof(tok));
    int sl = wifi_form_get(body, got, "ssid", ssid, sizeof(ssid));
    int pl = wifi_form_get(body, got, "pass", pass, sizeof(pass));
    wifi_secure_zero(body, sizeof(body));
    esp_err_t ret;
    if (tl < 0 || !wifi_prov_check_token(tok)) {
        ESP_LOGW(TAG, "POST /connect: bad token");
        wifi_prov_note_bad_submit();
        ret = send_status(req, "403 Forbidden", "bad token");
    } else if (sl <= 0 || pl == -1 || pl == -2 || (pl > 0 && (pl < 8 || pl > 63))) {
        ret = send_status(req, "400 Bad Request", "invalid ssid/pass");
    } else {
        if (pl < 0) pass[0] = '\0';                     /* missing -> open network */
        esp_err_t e = wifi_prov_submit(ssid, pass);
        if (e == ESP_ERR_INVALID_STATE) ret = send_status(req, "409 Conflict", "busy");
        else {
            httpd_resp_set_status(req, "202 Accepted");
            httpd_resp_set_type(req, "application/json");
            ret = httpd_resp_sendstr(req, "{\"state\":\"connecting\"}");
        }
    }
    wifi_secure_zero(pass, sizeof(pass));
    wifi_secure_zero(tok, sizeof(tok));
    return ret;
}

static esp_err_t h_plan_key(httpd_req_t *req)
{
    ESP_LOGI(TAG, "POST /plan/key (%u bytes)", (unsigned)req->content_len);
    if (!host_ok(req)) return send_status(req, "403 Forbidden", "bad host");
    if (!req->content_len) return send_status(req, "400 Bad Request", "empty body");
    if (req->content_len > 1024) return send_status(req, "413 Payload Too Large", "body too large");
    /* Off the httpd stack: a 1 KB body plus the form parser overflows the task. */
    char *body = calloc(1, (size_t)req->content_len + 1);
    if (!body) return send_status(req, "500 Internal Server Error", "oom");
    char mask[32] = {0}, escaped[100];
    size_t got = 0;
    const size_t cap = (size_t)req->content_len + 1;
    /* Same cumulative budget as /connect (R1), not a fresh timer per byte. */
    body_rx_t rx = recv_body(req, body, cap, &got);
    if (rx == BODY_GONE) { free(body); return ESP_OK; }
    if (rx != BODY_OK) {
        free(body);
        ESP_LOGW(TAG, "POST /plan/key: body timeout (%u/%u bytes, budget %d ms)",
                 (unsigned)got, (unsigned)req->content_len, BODY_BUDGET_MS);
        return send_status(req, "408 Request Timeout", "body timeout");
    }
    bool has_key = false;
    char session[WIFI_PROV_TOKEN_LEN + 1];
    wifi_prov_token_copy(session);   /* snapshot: a rotation must not tear the compare (R5) */
    esp_err_t err = wifi_plan_key_form(body, got, session, mask, sizeof(mask), &has_key);
    wifi_secure_zero(session, sizeof(session));
    wifi_secure_zero(body, cap);
    free(body);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "POST /plan/key rejected: %s", esp_err_to_name(err));
        if (err == ESP_ERR_INVALID_STATE) return send_status(req, "403 Forbidden", "invalid session");
        return send_status(req, "400 Bad Request", "invalid key request");
    }
    wifi_json_escape(mask, escaped, sizeof(escaped));
    ESP_LOGI(TAG, "POST /plan/key -> %s has_key=%d", esp_err_to_name(err), (int)has_key);
    char response[160];
    snprintf(response, sizeof(response), "{\"has_key\":%s,\"mask\":\"%s\"}", has_key ? "true" : "false", escaped);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, response);
}

static const char *const k_probes[] = {
    "/hotspot-detect.html", "/library/test/success.html",     /* Apple */
    "/generate_204", "/gen_204",                              /* Android */
    "/connecttest.txt", "/ncsi.txt", "/redirect",             /* Windows */
    "/canonical.html", "/success.txt",                        /* Firefox */
};

esp_err_t wifi_portal_start(void)
{
    if (s_srv) return ESP_OK;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;
    cfg.max_open_sockets = 4;
    cfg.lru_purge_enable = true;
    cfg.max_uri_handlers = 16;
    cfg.stack_size = 8192;
    cfg.recv_wait_timeout = BODY_WAIT_S;   /* finite per-read wait; see BODY_BUDGET_MS */
    cfg.send_wait_timeout = BODY_WAIT_S;   /* a client that never reads the 408 must not add the 5 s default */
    esp_err_t err = httpd_start(&s_srv, &cfg);
    if (err != ESP_OK) { s_srv = NULL; return err; }
    s_last_scan_ms = -SCAN_TTL_MS;

    const httpd_uri_t routes[] = {
        { .uri = "/",        .method = HTTP_GET,  .handler = h_root },
        { .uri = "/scan",    .method = HTTP_GET,  .handler = h_scan },
        { .uri = "/status",  .method = HTTP_GET,  .handler = h_status },
        { .uri = "/connect", .method = HTTP_POST, .handler = h_connect },
        { .uri = "/plan/key", .method = HTTP_POST, .handler = h_plan_key },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++)
        httpd_register_uri_handler(s_srv, &routes[i]);
    for (size_t i = 0; i < sizeof(k_probes) / sizeof(k_probes[0]); i++) {
        httpd_uri_t u = { .uri = k_probes[i], .method = HTTP_GET, .handler = h_probe };
        httpd_register_uri_handler(s_srv, &u);
    }
    httpd_register_err_handler(s_srv, HTTPD_404_NOT_FOUND, h_404);
    ESP_LOGI(TAG, "portal on http://" WIFI_PROV_AP_IP "/");
    return ESP_OK;
}

void wifi_portal_stop(void)
{
    if (s_srv) { httpd_stop(s_srv); s_srv = NULL; }
}
