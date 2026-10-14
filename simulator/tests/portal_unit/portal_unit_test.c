/* Captive-portal handler unit test (firmware transport, host-executable).
 *
 * R3: GET /scan must apply the same Host gate as the rest of the portal before
 *     it starts a scan, reads results or emits the session token.
 * R1: POST /connect must bound the body receive on the monotonic clock so a
 *     client that declares a Content-Length and then stalls cannot hold the
 *     handler (and therefore httpd_stop) open.
 *
 * It compiles the real components/wifi/src/wifi_portal.c and the real pure-C
 * wifi_util.c against shim/ + portal_fakes.c, then invokes the registered URI
 * handlers directly with a scripted socket feed and a controlled clock.
 * Build: simulator/tests/portal_unit/build_portal_unit.bat (Windows) or
 *        simulator/tests/portal_unit/build_portal_unit.sh (Linux). */
#include <stdio.h>
#include <string.h>

#include "esp_http_server.h"
#include "portal_unit.h"

#define BODY_MAX 256
#define BUDGET_US (5 * 1000 * 1000)

static int g_fail;

static void check(int cond, const char *what)
{
    printf("  %s  %s\n", cond ? "PASS" : "FAIL", what);
    if (!cond) g_fail++;
}

static void portal_up(void)
{
    wifi_portal_stop();      /* wifi_portal_start() is a no-op while a server is up */
    pu_reset();
    pu_reset_wifi_doubles();
    if (wifi_portal_start() != ESP_OK) {
        printf("  FAIL  wifi_portal_start\n");
        g_fail++;
    }
}

static esp_err_t call(const char *uri, httpd_method_t method, httpd_req_t *req)
{
    pu_route_t *rt = pu_route(uri, method);
    if (!rt) {
        printf("  FAIL  route %s not registered\n", uri);
        g_fail++;
        return ESP_FAIL;
    }
    pu_begin_response();
    return rt->handler(req);
}

static httpd_req_t req_of(const char *host, size_t content_len)
{
    httpd_req_t r;
    r.host = host;
    r.content_len = content_len;
    return r;
}

/* ---------------- R3: /scan Host gate ---------------- */
static void test_scan_host_gate(void)
{
    printf("R3 GET /scan Host gate\n");
    const char *token = pu_get_token();

    portal_up();
    pu_clear_scan_kicked();
    httpd_req_t bad = req_of("evil.invalid", 0);
    check(call("/scan", HTTP_GET, &bad) == ESP_OK, "evil.invalid: handler completes");
    check(!strcmp(pu_status_code(), "302"), "evil.invalid: fixed redirect status 302");
    check(!strcmp(g_resp_location, "http://192.168.4.1/"), "evil.invalid: Location is the fixed portal URL");
    check(strstr(g_resp, token) == NULL, "evil.invalid: response carries no token");
    check(strstr(g_resp, "\"aps\"") == NULL, "evil.invalid: response carries no scan list");
    check(!pu_scan_kicked(), "evil.invalid: no scan was started");

    pu_clear_scan_kicked();
    httpd_req_t missing = req_of(NULL, 0);
    call("/scan", HTTP_GET, &missing);
    check(!strcmp(pu_status_code(), "302"), "missing Host: 302");
    check(strstr(g_resp, token) == NULL, "missing Host: no token");
    check(!pu_scan_kicked(), "missing Host: no scan was started");

    pu_clear_scan_kicked();
    httpd_req_t loopback = req_of("127.0.0.1:8732", 0);
    call("/scan", HTTP_GET, &loopback);
    check(!strcmp(pu_status_code(), "302"), "127.0.0.1:8732 (host-only allowlist): 302");
    check(!pu_scan_kicked(), "127.0.0.1:8732: no scan was started");

    pu_clear_scan_kicked();
    httpd_req_t toolong = req_of("192.168.4.1.aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 0);
    call("/scan", HTTP_GET, &toolong);
    check(!strcmp(pu_status_code(), "302"), "over-long Host: 302");
    check(!pu_scan_kicked(), "over-long Host: no scan was started");

    /* tolerated Hosts keep working and keep the documented headers */
    const char *ssids[] = { "MyNet", "Other" };
    const int rssi[] = { -40, -70 };
    pu_set_aps(ssids, rssi, 2);
    pu_clear_scan_kicked();
    httpd_req_t ok = req_of("192.168.4.1", 0);
    call("/scan", HTTP_GET, &ok);
    check(!strcmp(pu_status_code(), "200"), "192.168.4.1: 200");
    check(strstr(g_resp, "\"aps\"") != NULL, "192.168.4.1: scan list present");
    check(strstr(g_resp, token) != NULL, "192.168.4.1: token present");
    check(!strcmp(g_resp_cache, "no-store"), "192.168.4.1: Cache-Control: no-store");
    check(!strcmp(g_resp_type, "application/json"), "192.168.4.1: application/json");

    httpd_req_t okport = req_of("192.168.4.1:80", 0);
    call("/scan", HTTP_GET, &okport);
    check(!strcmp(pu_status_code(), "200"), "192.168.4.1:80: 200 (existing helper behaviour kept)");
    check(strstr(g_resp, token) != NULL, "192.168.4.1:80: token present");

    /* /status keeps its documented exception: no Host gate, still no token */
    httpd_req_t status = req_of(NULL, 0);
    call("/status", HTTP_GET, &status);
    check(!strcmp(pu_status_code(), "200"), "/status without Host: 200 (exception kept)");
    check(strstr(g_resp, token) == NULL, "/status: no token");
}

/* ---------------- /connect pre-body validation ---------------- */
static void test_connect_prechecks(void)
{
    printf("POST /connect pre-body checks\n");
    portal_up();

    httpd_req_t bad_host = req_of("evil.invalid", 32);
    call("/connect", HTTP_POST, &bad_host);
    check(!strcmp(pu_status_code(), "403"), "bad Host: 403");
    check(g_recv_calls == 0, "bad Host: body never read");

    httpd_req_t empty = req_of("192.168.4.1", 0);
    call("/connect", HTTP_POST, &empty);
    check(!strcmp(pu_status_code(), "400"), "empty body: 400");

    httpd_req_t too_big = req_of("192.168.4.1", BODY_MAX + 1);
    call("/connect", HTTP_POST, &too_big);
    check(!strcmp(pu_status_code(), "413"), "over-long body: 413");
    check(g_recv_calls == 0, "over-long body: body never read");
    check(g_submit_calls == 0, "over-long body: no submit");
}

/* ---------------- R1: stalled body ---------------- */
static void test_connect_stalled_body(void)
{
    printf("R1 POST /connect, declared 256 bytes, client stalls\n");
    portal_up();
    check(g_config.recv_wait_timeout == 1, "httpd configured with a finite 1 s per-read wait");
    check(g_config.send_wait_timeout == 1, "httpd configured with a finite 1 s send wait");

    g_feed = "ssid=TEST";        /* the reproduction request's partial body */
    g_feed_len = strlen(g_feed);
    g_timeout_us = 1000 * 1000;  /* every blocking read that times out costs 1 s */
    const int64_t t0 = g_now_us;

    httpd_req_t r = req_of("192.168.4.1", BODY_MAX);
    const esp_err_t e = call("/connect", HTTP_POST, &r);
    const int64_t elapsed_us = g_now_us - t0;

    check(e == ESP_OK, "handler returns (no unbounded retry loop)");
    check(!strcmp(pu_status_code(), "408"), "408 Request Timeout");
    check(g_submit_calls == 0, "failed request never calls wifi_prov_submit");
    check(g_feed_pos == g_feed_len, "no bytes were invented");
    check(g_recv_calls <= 6, "blocking reads bounded by the 5 s budget / 1 s wait");
    check(elapsed_us <= BUDGET_US + 1000 * 1000, "elapsed <= budget + one per-read wait");
    check(strstr(g_resp, "ssid=TEST") == NULL, "response does not echo the partial body");
}

/* ---------------- R1: slow trickle must not reset the budget ---------------- */
static void test_connect_slow_trickle(void)
{
    printf("R1 POST /connect, 1 byte per 200 ms\n");
    portal_up();

    char body[BODY_MAX + 1];
    const char *tok = pu_get_token();
    int n = snprintf(body, sizeof(body), "token=%s&ssid=SLOW&pass=12345678&pad=", tok);
    while (n < BODY_MAX) body[n++] = 'A';
    body[BODY_MAX] = 0;

    g_feed = body;
    g_feed_len = BODY_MAX;
    g_chunk_max = 1;                    /* one byte per read */
    g_delay_us = 200 * 1000;            /* ... every 200 ms */
    const int64_t t0 = g_now_us;

    httpd_req_t r = req_of("192.168.4.1", BODY_MAX);
    call("/connect", HTTP_POST, &r);
    const int64_t elapsed_us = g_now_us - t0;

    check(!strcmp(pu_status_code(), "408"), "slow trickle: 408 (budget is cumulative, not per byte)");
    check(g_feed_pos < BODY_MAX, "slow trickle: gave up before the whole body arrived");
    check(g_recv_calls <= 26, "slow trickle: bounded read count (no per-byte budget reset)");
    check(elapsed_us <= BUDGET_US + 200 * 1000, "slow trickle: elapsed <= budget + one read");
    check(g_submit_calls == 0, "slow trickle: no submit");
}

/* ---------------- R1: peer disconnect / read error ---------------- */
static void test_connect_peer_gone(void)
{
    printf("R1 POST /connect, peer closes and socket error mid-body\n");
    portal_up();
    g_feed = "ssid=TEST";
    g_feed_len = strlen(g_feed);

    g_peer_mode = 1;                    /* FIN after the partial body */
    httpd_req_t fin = req_of("192.168.4.1", BODY_MAX);
    const esp_err_t e1 = call("/connect", HTTP_POST, &fin);
    check(e1 == ESP_OK, "FIN: handler ends (socket close is up to httpd)");
    check(g_resp_len == 0, "FIN: no response is written to a gone peer");
    check(g_submit_calls == 0, "FIN: no submit");

    portal_up();
    g_feed = "ssid=TEST";
    g_feed_len = strlen(g_feed);
    g_peer_mode = 2;                    /* socket error */
    httpd_req_t err = req_of("192.168.4.1", BODY_MAX);
    call("/connect", HTTP_POST, &err);
    check(g_submit_calls == 0, "socket error: no submit");
    check(g_resp_len == 0, "socket error: no response written");
}

/* ---------------- complete / rejected bodies ---------------- */
static void test_connect_complete(void)
{
    printf("POST /connect complete and rejected bodies\n");
    portal_up();
    const char *tok = pu_get_token();

    char body[256];
    snprintf(body, sizeof(body), "token=%s&ssid=MyNet&pass=12345678", tok);
    g_feed = body;
    g_feed_len = strlen(body);
    httpd_req_t ok = req_of("192.168.4.1", g_feed_len);
    call("/connect", HTTP_POST, &ok);
    check(!strcmp(pu_status_code(), "202"), "valid body: 202");
    check(g_submit_calls == 1, "valid body: submit called once");
    check(!strcmp(g_submit_ssid, "MyNet"), "valid body: ssid forwarded");
    check(!strcmp(g_submit_pass, "12345678"), "valid body: password forwarded");

    portal_up();
    snprintf(body, sizeof(body), "token=%s&ssid=OpenNet", pu_get_token());
    g_feed = body;
    g_feed_len = strlen(body);
    httpd_req_t open = req_of("192.168.4.1", g_feed_len);
    call("/connect", HTTP_POST, &open);
    check(!strcmp(pu_status_code(), "202"), "missing pass field: 202 (open network)");
    check(g_submit_calls == 1 && g_submit_pass[0] == 0, "missing pass field: empty password forwarded");

    portal_up();
    snprintf(body, sizeof(body), "token=%s&ssid=MyNet&pass=12345678", "ffffffffffffffffffffffffffffffff");
    g_feed = body;
    g_feed_len = strlen(body);
    httpd_req_t badtok = req_of("192.168.4.1", g_feed_len);
    call("/connect", HTTP_POST, &badtok);
    check(!strcmp(pu_status_code(), "403"), "wrong token: 403");
    check(g_submit_calls == 0, "wrong token: no submit");
    check(g_bad_submits == 1, "wrong token: counted as a bad submit");

    portal_up();
    snprintf(body, sizeof(body), "token=%s&ssid=MyNet&pass=abc", pu_get_token());
    g_feed = body;
    g_feed_len = strlen(body);
    httpd_req_t short_pass = req_of("192.168.4.1", g_feed_len);
    call("/connect", HTTP_POST, &short_pass);
    check(!strcmp(pu_status_code(), "400"), "3-char password: 400");
    check(g_submit_calls == 0, "3-char password: no submit");
}

/* ---------------- pr-8: /plan/key session check + body deadline ---------------- */
static void test_plan_key(void)
{
    printf("POST /plan/key session check and body deadline\n");
    portal_up();

    char body[256];
    snprintf(body, sizeof(body), "token=%s&plan=opencode_go&action=status&key=", pu_get_token());
    g_plan_key_calls = 0;
    g_feed = body;
    g_feed_len = strlen(body);
    g_feed_pos = 0;
    httpd_req_t ok = req_of("192.168.4.1", g_feed_len);
    call("/plan/key", HTTP_POST, &ok);
    check(!strcmp(pu_status_code(), "200"), "current session: 200");
    check(g_plan_key_calls == 1, "current session: reaches the plan-key worker once");

    /* A session update (Set key) publishes a new token; the retired one must be
       rejected before any plan-key work happens (R5). */
    snprintf(body, sizeof(body), "token=%s&plan=opencode_go&action=set&key=0123456789",
             "00000000000000000000000000000000");
    g_plan_key_calls = 0;
    g_feed = body;
    g_feed_len = strlen(body);
    g_feed_pos = 0;
    httpd_req_t stale = req_of("192.168.4.1", g_feed_len);
    call("/plan/key", HTTP_POST, &stale);
    check(!strcmp(pu_status_code(), "403"), "retired session: 403");
    check(g_plan_key_calls == 0, "retired session: worker never invoked");

    /* Same finite body deadline as /connect (R1). */
    const int before = g_recv_calls;
    g_plan_key_calls = 0;
    g_feed = "token=";
    g_feed_len = 6;
    g_feed_pos = 0;
    g_timeout_us = 1000 * 1000;
    const int64_t t0 = g_now_us;
    httpd_req_t stall = req_of("192.168.4.1", 512);
    call("/plan/key", HTTP_POST, &stall);
    const int64_t elapsed_us = g_now_us - t0;
    check(!strcmp(pu_status_code(), "408"), "half body: 408");
    check(g_plan_key_calls == 0, "half body: worker never invoked");
    check(g_recv_calls - before <= 7, "half body: blocking reads bounded by the budget");
    check(elapsed_us <= BUDGET_US + 1000 * 1000, "half body: elapsed <= budget + one read");

    /* 1 byte / 200 ms must run out the 5 s budget, not the first 1 s read. */
    g_plan_key_calls = 0;
    g_feed = "token=";
    g_feed_len = 6;
    g_feed_pos = 0;
    g_chunk_max = 1;
    g_delay_us = 200 * 1000;
    g_timeout_us = 1000 * 1000;
    const int64_t t1 = g_now_us;
    httpd_req_t trickle = req_of("192.168.4.1", 512);
    call("/plan/key", HTTP_POST, &trickle);
    const int64_t trickle_us = g_now_us - t1;
    check(!strcmp(pu_status_code(), "408"), "plan key slow trickle: 408");
    check(g_plan_key_calls == 0, "plan key slow trickle: worker never invoked");
    check(trickle_us >= 4 * 1000 * 1000, "plan key slow trickle: waits out the cumulative budget");
    check(trickle_us <= BUDGET_US + 1000 * 1000, "plan key slow trickle: elapsed <= budget + one read");
    g_chunk_max = 0;
    g_delay_us = 0;

    httpd_req_t bad_host = req_of("evil.invalid", 64);
    call("/plan/key", HTTP_POST, &bad_host);
    check(!strcmp(pu_status_code(), "403"), "bad Host: 403");
}

/* Stop while a body read is stalled. Disable and the AP timer use the same
 * wifi_portal_stop(); the handler must still return inside the body budget. */
static void test_stop_during_stall(void)
{
    printf("R1 stop while POST /connect body is stalled\n");
    portal_up();
    g_feed = "ssid=TEST";
    g_feed_len = strlen(g_feed);
    g_timeout_us = 1000 * 1000;
    g_stop_on_timeout = 1;
    const int64_t t0 = g_now_us;
    httpd_req_t r = req_of("192.168.4.1", BODY_MAX);
    const esp_err_t e = call("/connect", HTTP_POST, &r);
    check(g_httpd_stopped == 1, "stop during stall reaches httpd_stop()");
    check(e == ESP_OK, "handler still returns after stop");
    check(!strcmp(pu_status_code(), "408"), "stop during stall still answers 408");
    check(g_submit_calls == 0, "stop during stall does not submit");
    check(g_now_us - t0 <= BUDGET_US + 1000 * 1000, "stop during stall stays inside the body budget");
}

/* ---------------- wifi_portal_stop keeps working ---------------- */
static void test_portal_stop(void)
{
    printf("wifi_portal_stop\n");
    portal_up();
    g_httpd_stopped = 0;
    wifi_portal_stop();
    check(g_httpd_stopped == 1, "stop reaches httpd_stop()");
    check(wifi_portal_start() == ESP_OK, "portal can be started again after stop");
}

int main(void)
{
    printf("=== portal_unit_test: firmware wifi_portal.c handlers ===\n");
    test_scan_host_gate();
    test_connect_prechecks();
    test_connect_stalled_body();
    test_connect_slow_trickle();
    test_connect_peer_gone();
    test_connect_complete();
    test_plan_key();
    test_stop_during_stall();
    test_portal_stop();
    printf("=== %s (%d failure%s) ===\n", g_fail ? "FAILED" : "ALL PASS", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
