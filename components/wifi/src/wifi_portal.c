/* Captive portal HTTP server (design v2 §3, §4). Port 80, 4 sockets.
 * Page: components/wifi/web/portal.html, embedded as text; every "{{TOKEN}}"
 * in it is replaced by the session token when served. The token is also
 * returned by GET /scan. */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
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

/* httpd per-read wait: a client that stalls must not hold a handler for the
 * default 5 s per read, because httpd_stop() waits for handlers to return. */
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
    /* One byte before the end marker is the NUL EMBED_TXTFILES appends. Going through
       uintptr_t keeps that intent: portal_html_end[] is an unsized linker symbol, so GCC
       reads it as an array of INT_MAX bytes and flags the plain -1 as a subscript of -1. */
    const char *end = (const char *)((uintptr_t)portal_html_end - 1);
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

static esp_err_t h_connect(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Connection", "close");
    send_status(req, "410 Gone", "Configure Wi-Fi on the device screen");
    return ESP_FAIL; /* Close without reusing an unread legacy request body. */
}

static esp_err_t h_plan_key(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Connection", "close");
    send_status(req, "410 Gone", "Configure subscriptions in paired Phone control");
    return ESP_FAIL;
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
    cfg.recv_wait_timeout = BODY_WAIT_S;   /* finite per-read wait */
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
