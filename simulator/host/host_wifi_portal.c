/* host_wifi_portal.c -- wifi_prov_* (wifi.h v2) for the simulator + the captive
 * portal as a real local HTTP server on 127.0.0.1:8732 (design v2 §2-§4, §6, §10).
 *
 * Mirrors components/wifi/src/wifi_prov.c + wifi_portal.c (艾拉, de2fc13):
 *  - per wifi_prov_start(): fresh SoftAP "BOX3-XXXX", random 8-char password
 *    (no 0/O/1/l/I) and 16-byte hex token; neither is ever logged or written
 *    to disk (the AP password lives only in the status struct for the screen);
 *  - routes: GET / (portal.html, {{TOKEN}} replaced), GET /scan, POST /connect,
 *    GET /status, captive probes + unknown paths -> 302 http://192.168.4.1/;
 *  - Host must be 192.168.4.1, 192.168.4.1:80 (the firmware's default-port
 *    spelling) or 127.0.0.1:8732 (the simulator's own address) for /, /scan,
 *    /connect and /plan/key (GET -> 302 /, POST -> 403); /status has no Host
 *    check. The simulator allowlist is not the firmware's: it adds its
 *    loopback address so the harness can drive the portal on the host;
 *  - POST /connect: 413 body > 256, 403 bad token/Host (constant-time compare),
 *    400 bad input (never echoes pass), 409 already connecting, else 202;
 *  - wifi_prov_new_session() (WIFI_CMD_PROV_NEW_SESSION) rotates the session
 *    token of a live AP without restarting it, so Set key invalidates the old
 *    token while the hotspot and its clients stay up (R5);
 *  - a request that declares a Content-Length and then stalls is bounded the
 *    same way the firmware bounds it (R1): 1 s per read, 5 s for the whole
 *    request, then 408 + close, so a stuck client cannot block the portal
 *    thread (and with it Stop/Disable) indefinitely;
 *  - closes on stop, 5-minute timeout (`wifi clock +<s>` fast-forwards),
 *    3 s after success, or after 5 failed submissions.
 * No DNS hijack on the host (design §10). */
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
typedef SOCKET sock_t;
#define SOCK_BAD INVALID_SOCKET
#define sock_close closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define SOCK_BAD (-1)
#define sock_close close
#endif

#include "host_os.h"
#include "host_sim.h"
#include "wifi.h"

#define PORTAL_PORT 8732
#define PROV_TIMEOUT_S 300
#define CONNECT_DELAY_MS 800
#define DONE_GRACE_MS 3000
#define MAX_BAD_SUBMITS 5
#define MAX_BODY 1024
#define SCAN_CACHE_MS 10000
/* Bounded request receive (R1): one finite wait per read and one cumulative
 * budget for the whole request, mirroring BODY_BUDGET_MS/BODY_WAIT_S in
 * components/wifi/src/wifi_portal.c. */
#define REQ_WAIT_MS 1000
#define REQ_BUDGET_MS 5000

void host_wifi_bump(void);
int host_wifi_probe_creds(const char *ssid, const char *pass);
void host_wifi_adopt(const char *ssid, const char *pass);
int host_wifi_ap_snapshot(wifi_ap_t *out, int max);

static CRITICAL_SECTION s_plock;
static bool s_plock_init;
static wifi_prov_status_t s_ps;
static char s_token[33];
static bool s_open;              /* AP + HTTP up */
static int64_t s_clock_ofs_ms;   /* `wifi clock +<s>` */
static int64_t s_deadline_ms;
static int64_t s_done_at_ms;
static int64_t s_attempt_at_ms;
static char s_try_ssid[33];
static char s_try_pass[65];
static const char *s_reason = "";
static int s_bad;
static uint64_t s_rng;
static int64_t s_scan_at_ms = -SCAN_CACHE_MS;
static wifi_ap_t s_scan_cache[20];
static int s_scan_n;
static HANDLE s_srv_thread;

static void plock(void)
{
    if (!s_plock_init) { InitializeCriticalSection(&s_plock); s_plock_init = true; }
    EnterCriticalSection(&s_plock);
}
static void punlock(void) { LeaveCriticalSection(&s_plock); }
static void pzero(void *p, size_t n) { volatile unsigned char *v = p; while (n--) *v++ = 0; }
static int64_t pnow(void) { return (int64_t)GetTickCount64() + s_clock_ofs_ms; }

static uint32_t rnd(void)
{
    if (!s_rng) s_rng = ((uint64_t)time(NULL) << 20) ^ (uint64_t)GetTickCount64() ^ (uint64_t)(uintptr_t)&s_rng;
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17;
    return (uint32_t)(s_rng >> 16);
}

void host_wifi_prov_seed(unsigned n) { plock(); s_rng = 0x9E3779B97F4A7C15ull ^ n; if (!s_rng) s_rng = 1; punlock(); }
void host_wifi_clock_advance(int seconds) { plock(); s_clock_ofs_ms += (int64_t)seconds * 1000; punlock(); }
int host_wifi_portal_open(void) { plock(); int o = s_open; punlock(); return o; }

static void set_state(wifi_prov_state_t st) { if (s_ps.state != st) { s_ps.state = st; host_wifi_bump(); } }

static void close_locked(wifi_prov_state_t as)
{
    s_open = false;
    pzero(s_token, sizeof(s_token));
    pzero(s_ps.ap_pass, sizeof(s_ps.ap_pass));
    pzero(s_try_pass, sizeof(s_try_pass));
    s_ps.clients = 0;
    s_ps.seconds_left = 0;
    s_ps.state = as;
    host_wifi_bump();
    printf("wifi: prov AP closed (%d)\n", (int)as);
}

esp_err_t wifi_prov_start(void)
{
    plock();
    if (s_open && s_ps.state != WIFI_PROV_DONE) {
        s_deadline_ms = pnow() + PROV_TIMEOUT_S * 1000LL;
        s_ps.seconds_left = PROV_TIMEOUT_S;
        host_wifi_bump();
        punlock();
        return ESP_OK;
    }
    static const char alpha[] = "23456789abcdefghijkmnopqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ";
    memset(&s_ps, 0, sizeof(s_ps));
    snprintf(s_ps.ap_ssid, sizeof(s_ps.ap_ssid), "BOX3-B3A5"); /* fake STA MAC 24:0A:C4:12:B3:A5 */
    for (int i = 0; i < 8; i++) s_ps.ap_pass[i] = alpha[rnd() % (sizeof(alpha) - 1)];
    s_ps.ap_pass[8] = 0;
    for (int i = 0; i < 16; i++) snprintf(s_token + i * 2, 3, "%02x", rnd() & 0xff);
    s_ps.state = WIFI_PROV_WAITING;
    s_ps.seconds_left = PROV_TIMEOUT_S;
    s_deadline_ms = pnow() + PROV_TIMEOUT_S * 1000LL;
    s_bad = 0;
    s_reason = "";
    s_open = true;
    host_wifi_bump();
    punlock();
    printf("wifi: prov AP \"BOX3-B3A5\" up (pass=***, token=***), portal http://127.0.0.1:%d/\n", PORTAL_PORT);
    return ESP_OK;
}

/* Rotate the session token of a live AP without restarting it (R5): same AP
 * name and password, same connected clients, new token, countdown restarted.
 * With no AP up there is nothing to rotate, so it is a normal new session. */
esp_err_t wifi_prov_new_session(void)
{
    plock();
    if (!s_open) {
        punlock();
        return wifi_prov_start();
    }
    for (int i = 0; i < 16; i++) snprintf(s_token + i * 2, 3, "%02x", rnd() & 0xff);
    s_deadline_ms = pnow() + PROV_TIMEOUT_S * 1000LL;
    s_ps.seconds_left = PROV_TIMEOUT_S;
    host_wifi_bump();
    punlock();
    printf("wifi: prov session token rotated (token=***)\n");
    return ESP_OK;
}

esp_err_t wifi_prov_stop(void)
{
    plock();
    if (s_open) close_locked(WIFI_PROV_OFF);
    else if (s_ps.state != WIFI_PROV_OFF) { s_ps.state = WIFI_PROV_OFF; host_wifi_bump(); }
    punlock();
    return ESP_OK;
}

void wifi_prov_get_status(wifi_prov_status_t *out)
{
    if (!out) return;
    plock();
    *out = s_ps;
    punlock();
}

static void fail_locked(const char *reason)
{
    s_reason = reason;
    pzero(s_try_pass, sizeof(s_try_pass));
    set_state(WIFI_PROV_FAILED);
    printf("wifi: portal attempt for \"%s\" failed: %s\n", s_try_ssid, reason);
    if (++s_bad >= MAX_BAD_SUBMITS) close_locked(WIFI_PROV_FAILED);
}

/* Called from host_wifi.c's worker every ~20 ms. */
void host_wifi_prov_tick(void)
{
    plock();
    if (!s_open) { punlock(); return; }
    const int64_t t = pnow();
    if (s_ps.state == WIFI_PROV_CONNECTING && t >= s_attempt_at_ms) {
        char ssid[33], pass[65];
        memcpy(ssid, s_try_ssid, sizeof(ssid));
        memcpy(pass, s_try_pass, sizeof(pass));
        punlock();
        const int r = host_wifi_probe_creds(ssid, pass);
        if (r == 1) host_wifi_adopt(ssid, pass);
        pzero(pass, sizeof(pass));
        plock();
        if (!s_open || s_ps.state != WIFI_PROV_CONNECTING) { punlock(); return; }
        if (r == 1) {
            pzero(s_try_pass, sizeof(s_try_pass));
            s_done_at_ms = t + DONE_GRACE_MS;
            set_state(WIFI_PROV_DONE);
        } else fail_locked(r == 0 ? "auth" : "no_ap");
    } else if (s_ps.state == WIFI_PROV_DONE && t >= s_done_at_ms) {
        close_locked(WIFI_PROV_DONE);
    } else if (s_ps.state != WIFI_PROV_DONE && s_ps.state != WIFI_PROV_CONNECTING) {
        int64_t left = (s_deadline_ms - t + 999) / 1000;
        if (left <= 0) close_locked(WIFI_PROV_TIMEOUT);
        else if ((uint16_t)left != s_ps.seconds_left) { s_ps.seconds_left = (uint16_t)left; host_wifi_bump(); }
    }
    punlock();
}

/* ---------------- HTTP ---------------- */
static bool ct_eq(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    unsigned char d = (unsigned char)(la != lb);
    for (size_t i = 0; i < lb; i++) d |= (unsigned char)(a[i < la ? i : 0] ^ b[i]);
    return d == 0 && lb > 0;
}

static void send_all(sock_t c, const char *p, size_t n)
{
    while (n) {
        int k = (int)send(c, p, (int)n, 0);
        if (k <= 0) return;
        p += k; n -= (size_t)k;
    }
}

static void reply(sock_t c, int code, const char *ctype, const char *extra_hdr, const char *body, size_t blen)
{
    const char *txt = code == 200 ? "OK" : code == 202 ? "Accepted" : code == 302 ? "Found" : code == 400 ? "Bad Request"
                    : code == 403 ? "Forbidden" : code == 404 ? "Not Found" : code == 409 ? "Conflict"
                    : code == 408 ? "Request Timeout"
                    : code == 413 ? "Payload Too Large" : "Error";
    char h[512];
    int n = snprintf(h, sizeof(h), "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n%s\r\n",
                     code, txt, ctype, (unsigned)blen, extra_hdr ? extra_hdr : "");
    send_all(c, h, (size_t)n);
    if (blen) send_all(c, body, blen);
}

static void redirect(sock_t c) { reply(c, 302, "text/plain", "Location: http://192.168.4.1/\r\n", "", 0); }
static void text(sock_t c, int code, const char *msg) { reply(c, code, "text/plain; charset=utf-8", NULL, msg, strlen(msg)); }

static bool host_ok(const char *host)
{
    return !strcmp(host, "192.168.4.1") || !strcmp(host, "192.168.4.1:80") || !strcmp(host, "127.0.0.1:8732");
}

static int hexv(int ch) { return isdigit(ch) ? ch - '0' : (ch | 32) >= 'a' && (ch | 32) <= 'f' ? (ch | 32) - 'a' + 10 : -1; }

/* x-www-form-urlencoded field -> out (decoded); returns length or -1 (missing/too long/bad). */
static int form_get(const char *body, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key);
    const char *p = body;
    while (p && *p) {
        const char *amp = strchr(p, '&');
        const char *end = amp ? amp : p + strlen(p);
        if ((size_t)(end - p) > kl && !strncmp(p, key, kl) && p[kl] == '=') {
            size_t o = 0;
            for (const char *q = p + kl + 1; q < end; q++) {
                int ch = (unsigned char)*q;
                if (ch == '+') ch = ' ';
                else if (ch == '%') {
                    if (end - q < 3) return -1;
                    int h1 = hexv(q[1]), h2 = hexv(q[2]);
                    if (h1 < 0 || h2 < 0) return -1;
                    ch = h1 * 16 + h2; q += 2;
                }
                if (o + 1 >= cap) { out[0] = 0; return -1; }
                out[o++] = (char)ch;
            }
            out[o] = 0;
            return (int)o;
        }
        p = amp ? amp + 1 : NULL;
    }
    return -1;
}

static char *load_portal_html(size_t *len)
{
    const char *cands[] = { "../components/wifi/web/portal.html", "components/wifi/web/portal.html" };
    char path[MAX_PATH];
    for (int i = 0; i < 2; i++) {
        snprintf(path, sizeof(path), "%s/%s", host_sim_dir(), cands[i]);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        char *b = malloc(65536);
        size_t n = b ? fread(b, 1, 65535, f) : 0;
        fclose(f);
        if (!b) return NULL;
        b[n] = 0;
        *len = n;
        return b;
    }
    static const char fallback[] =
        "<!doctype html><html><head><meta charset=utf-8><meta name=viewport content=\"width=device-width\">"
        "<title>BOX3 Wi-Fi</title></head><body><h1>BOX3 Wi-Fi setup (sim fallback)</h1>"
        "<form method=post action=/connect><input name=ssid placeholder=SSID><input name=pass type=password>"
        "<input type=hidden name=token value=\"{{TOKEN}}\"><button>Connect</button></form></body></html>";
    char *b = malloc(sizeof(fallback));
    memcpy(b, fallback, sizeof(fallback));
    *len = sizeof(fallback) - 1;
    return b;
}

static void h_root(sock_t c, const char *token)
{
    size_t n = 0;
    char *html = load_portal_html(&n);
    if (!html) { text(c, 500, "no page"); return; }
    size_t cap = n + 64 * 33 + 1, o = 0;
    char *out = malloc(cap);
    for (size_t i = 0; i < n;) {
        if (!strncmp(html + i, "{{TOKEN}}", 9) && o + 32 < cap) { memcpy(out + o, token, 32); o += 32; i += 9; }
        else if (o + 1 < cap) out[o++] = html[i++];
        else break;
    }
    reply(c, 200, "text/html; charset=utf-8", NULL, out, o);
    pzero(out, o);
    free(out);
    free(html);
}

static void json_str(char *dst, size_t cap, const char *s)
{
    size_t o = 0;
    for (; *s && o + 7 < cap; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') { dst[o++] = '\\'; dst[o++] = (char)ch; }
        else if (ch < 0x20) o += (size_t)snprintf(dst + o, cap - o, "\\u%04x", ch);
        else dst[o++] = (char)ch;
    }
    dst[o] = 0;
}

static void h_scan(sock_t c, const char *token)
{
    plock();
    const int64_t t = pnow();
    if (t - s_scan_at_ms >= SCAN_CACHE_MS) {
        s_scan_n = host_wifi_ap_snapshot(s_scan_cache, 20);
        s_scan_at_ms = t;
    }
    char out[4096];
    size_t o = (size_t)snprintf(out, sizeof(out), "{\"aps\":[");
    for (int i = 0; i < s_scan_n; i++) {
        char e[80];
        json_str(e, sizeof(e), s_scan_cache[i].ssid);
        o += (size_t)snprintf(out + o, sizeof(out) - o, "%s{\"ssid\":\"%s\",\"rssi\":%d,\"secure\":%d}", i ? "," : "",
                              e, s_scan_cache[i].rssi, s_scan_cache[i].secure);
    }
    punlock();
    o += (size_t)snprintf(out + o, sizeof(out) - o, "],\"token\":\"%s\"}", token);
    reply(c, 200, "application/json", NULL, out, o);
}

static void h_status(sock_t c)
{
    wifi_prov_status_t ps;
    wifi_status_t ws;
    wifi_prov_get_status(&ps);
    wifi_get_status(&ws);
    const char *st = "waiting", *reason = "";
    char ip[16] = "";
    if (ps.state == WIFI_PROV_CONNECTING) st = "connecting";
    else if (ps.state == WIFI_PROV_DONE) {
        st = "connected";
        const uint8_t *b = (const uint8_t *)&ws.ip;
        snprintf(ip, sizeof(ip), "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    } else if (ps.state == WIFI_PROV_FAILED) {
        st = "failed";
        plock(); reason = s_reason[0] ? s_reason : "other"; punlock();
    } else if (ps.state == WIFI_PROV_TIMEOUT) { st = "failed"; reason = "timeout"; }
    char out[128];
    int n = snprintf(out, sizeof(out), "{\"state\":\"%s\",\"ip\":\"%s\",\"reason\":\"%s\"}", st, ip, reason);
    reply(c, 200, "application/json", NULL, out, (size_t)n);
}

static void h_connect(sock_t c, const char *body, size_t blen, bool host_good)
{
    /* same order as firmware wifi_portal.c: Host -> empty(400) -> size(413) -> token(403) */
    if (!host_good) { text(c, 403, "bad host"); return; }
    if (blen == 0) { text(c, 400, "empty body"); return; }
    if (blen > 256) { text(c, 413, "body too large"); return; }
    char tok[80] = "", ssid[40] = "", pass[80] = "";
    plock();
    const bool open = s_open;
    char cur[33];
    memcpy(cur, s_token, sizeof(cur));
    punlock();
    const int tl = form_get(body, "token", tok, sizeof(tok));
    if (!open || tl != 32 || !ct_eq(tok, cur)) {
        pzero(cur, sizeof(cur));
        text(c, 403, "forbidden");
        return;
    }
    pzero(cur, sizeof(cur));
    const int sl = form_get(body, "ssid", ssid, sizeof(ssid));
    int pl = form_get(body, "pass", pass, sizeof(pass));
    if (pl < 0 && !strstr(body, "pass=")) pl = 0, pass[0] = 0;
    if (sl < 1 || sl > 32 || pl < 0 || (pl != 0 && (pl < 8 || pl > 63))) {
        pzero(pass, sizeof(pass));
        text(c, 400, "invalid ssid or password length");
        return;
    }
    plock();
    if (s_ps.state == WIFI_PROV_CONNECTING || s_ps.state == WIFI_PROV_DONE) {
        punlock();
        pzero(pass, sizeof(pass));
        text(c, 409, "busy");
        return;
    }
    memcpy(s_try_ssid, ssid, (size_t)sl + 1);
    memcpy(s_try_pass, pass, (size_t)pl + 1);
    snprintf(s_ps.target_ssid, sizeof(s_ps.target_ssid), "%s", ssid);
    s_reason = "";
    s_attempt_at_ms = pnow() + CONNECT_DELAY_MS;
    set_state(WIFI_PROV_CONNECTING);
    punlock();
    printf("wifi: portal submit ssid=\"%s\" pass=%s\n", ssid, pl ? "***" : "(open)");
    pzero(pass, sizeof(pass));
    text(c, 202, "accepted");
}

esp_err_t wifi_plan_key_form(const char *, size_t, const char *, char *, size_t, bool *);
static void h_plan_key(sock_t c, const char *body, size_t length, bool host_good, const char *token)
{
    if (!host_good) { text(c, 403, "bad host"); return; }
    if (!length) { text(c, 400, "empty body"); return; }
    char mask[32] = {0}, escaped[100], response[160];
    bool has_key = false;
    esp_err_t err = wifi_plan_key_form(body, length, token, mask, sizeof(mask), &has_key);
    if (err != ESP_OK) { text(c, err == ESP_ERR_INVALID_STATE ? 403 : 400, "invalid key request"); return; }
    json_str(escaped, sizeof(escaped), mask);
    snprintf(response, sizeof(response), "{\"has_key\":%s,\"mask\":\"%s\"}", has_key ? "true" : "false", escaped);
    reply(c, 200, "application/json", NULL, response, strlen(response));
}

/* Closing a socket while request bytes are still unread makes Windows answer
 * with RST, which discards the response that was just written (observed on the
 * /connect 413 path). The firmware gets the same effect from
 * httpd_req_delete(), which purges the unread body before it closes the
 * session; do the same here, bounded. */
static void purge_then_close(sock_t c)
{
    char scratch[256];
    const uint64_t until = GetTickCount64() + 200;
    while (GetTickCount64() < until) {
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(c, &rs);
        struct timeval tv = { 0, 20000 };
        if (select((int)c + 1, &rs, NULL, NULL, &tv) <= 0) break;
        if (recv(c, scratch, (int)sizeof(scratch), 0) <= 0) break;
    }
    sock_close(c);
}

static void handle_client(sock_t c)
{
    char req[4096];
    size_t n = 0;
    char *hdr_end = NULL;
    const int64_t deadline_ms = (int64_t)GetTickCount64() + REQ_BUDGET_MS;
    bool timed_out = false;
    while (n < sizeof(req) - 1) {
        if ((int64_t)GetTickCount64() >= deadline_ms) { timed_out = true; break; }
        if (!host_wifi_portal_open()) { timed_out = true; break; }   /* Stop/Disable/AP timer */
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(c, &rs);
        struct timeval tv = { REQ_WAIT_MS / 1000, (REQ_WAIT_MS % 1000) * 1000 };
        if (select((int)c + 1, &rs, NULL, NULL, &tv) <= 0) continue;  /* re-check the budget */
        int k = (int)recv(c, req + n, (int)(sizeof(req) - 1 - n), 0);
        if (k <= 0) break;
        n += (size_t)k;
        req[n] = 0;
        hdr_end = strstr(req, "\r\n\r\n");
        if (hdr_end) {
            const char *cl = NULL;
            for (char *p = req; p < hdr_end; p++)
                if ((p == req || p[-1] == '\n') && !host_strncasecmp(p, "Content-Length:", 15)) cl = p + 15;
            size_t want = cl ? (size_t)strtoul(cl, NULL, 10) : 0;
            if (want > MAX_BODY) break; /* 413 below without reading it all */
            if (n - (size_t)(hdr_end + 4 - req) >= want) break;
        }
    }
    if (timed_out) {
        /* The headers may already be complete while the declared body is not:
           answer 408 and close instead of routing a half-received request. */
        static const char msg[] = "request timeout";
        reply(c, 408, "text/plain; charset=utf-8", NULL, msg, sizeof(msg) - 1);
        purge_then_close(c);
        return;
    }
    if (!hdr_end) { purge_then_close(c); return; }
    *hdr_end = 0;
    char method[8] = "", path[256] = "";
    sscanf(req, "%7s %255s", method, path);
    char *q = strchr(path, '?');
    if (q) *q = 0;
    char host[128] = "";
    size_t clen = 0;
    for (char *line = strstr(req, "\r\n"); line; line = strstr(line + 2, "\r\n")) {
        char *v = line + 2;
        if (!host_strncasecmp(v, "Host:", 5)) {
            v += 5; while (*v == ' ') v++;
            size_t l = strcspn(v, "\r\n");
            if (l >= sizeof(host)) l = sizeof(host) - 1;
            memcpy(host, v, l); host[l] = 0;
        } else if (!host_strncasecmp(v, "Content-Length:", 15)) clen = (size_t)strtoul(v + 15, NULL, 10);
    }
    const char *body = hdr_end + 4;
    size_t have = n - (size_t)(body - req);
    if (have > clen) have = clen;
    char bodybuf[MAX_BODY + 1];
    if (clen <= MAX_BODY) { memcpy(bodybuf, body, have); bodybuf[have] = 0; }
    const bool host_good = host_ok(host);

    plock();
    char token[33];
    memcpy(token, s_token, sizeof(token));
    if (s_ps.state == WIFI_PROV_WAITING) { s_ps.clients = 1; set_state(WIFI_PROV_CLIENT); }
    punlock();

    if (!strcmp(method, "POST")) {
        if (!strcmp(path, "/connect")) {
            if (clen > 256) text(c, 413, "body too large");
            else h_connect(c, bodybuf, have, host_good);
        } else if (!strcmp(path, "/plan/key")) {
            if (!host_good) text(c, 403, "bad host");
            else if (clen > MAX_BODY) text(c, 413, "body too large");
            else if (have != clen) text(c, 400, "incomplete body");
            else h_plan_key(c, bodybuf, have, host_good, token);
        } else text(c, 403, "forbidden");
    } else if (!strcmp(path, "/status")) {
        h_status(c);
    } else if (!strcmp(path, "/") || !strcmp(path, "/scan")) {
        if (!host_good) redirect(c);
        else if (path[1] == 0) h_root(c, token);
        else h_scan(c, token);
    } else {
        redirect(c); /* captive probes (/generate_204, /hotspot-detect.html, ...) and 404s */
    }
    pzero(token, sizeof(token));
    pzero(req, sizeof(req));
    pzero(bodybuf, sizeof(bodybuf));
    purge_then_close(c);
}

static DWORD WINAPI portal_proc(LPVOID arg)
{
    (void)arg;
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    sock_t ls = SOCK_BAD;
    uint64_t next_bind = 0;
    while (!host_sim_should_quit()) {
        const bool want = host_wifi_portal_open() != 0;
        if (want && ls == SOCK_BAD && GetTickCount64() >= next_bind) {
            ls = socket(AF_INET, SOCK_STREAM, 0);
            int one = 1;
            setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
            struct sockaddr_in a = { 0 };
            a.sin_family = AF_INET;
            a.sin_port = htons(PORTAL_PORT);
            a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            if (bind(ls, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(ls, 4) != 0) {
                printf("wifi: portal cannot bind 127.0.0.1:%d, retrying\n", PORTAL_PORT);
                sock_close(ls);
                ls = SOCK_BAD;
                next_bind = GetTickCount64() + 1000;
            }
        } else if (!want && ls != SOCK_BAD) {
            sock_close(ls);
            ls = SOCK_BAD;
        }
        if (ls == SOCK_BAD) { Sleep(20); continue; }
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(ls, &rs);
        struct timeval tv = { 0, 20000 };
        if (select((int)ls + 1, &rs, NULL, NULL, &tv) > 0) {
            sock_t c = accept(ls, NULL, NULL);
            if (c != SOCK_BAD) {
                if (host_wifi_portal_open()) handle_client(c);
                else sock_close(c);
            }
        }
    }
    if (ls != SOCK_BAD) sock_close(ls);
    return 0;
}

void host_wifi_portal_init(void)
{
    plock(); punlock();
    if (!s_srv_thread) s_srv_thread = CreateThread(NULL, 0, portal_proc, NULL, 0, NULL);
}
