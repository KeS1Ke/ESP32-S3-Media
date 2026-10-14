/* host_wifi.c -- simulator back end for the frozen wifi.h v1.0 (design §2/§4).
 *
 * Mirrors components/wifi semantics (艾拉, b25b680) without esp_wifi:
 *  - fake AP table from <sim dir>/wifi_aps.json (or `wifi aps <json|path>`),
 *    de-duplicated by SSID, sorted by RSSI, capped at WIFI_SIM_MAX_SCAN (20);
 *  - wifi_scan_start() is async (~600 ms); while CONNECTED a scan keeps the
 *    state CONNECTED and only bumps wifi_status_seq() when it finishes;
 *  - wifi_connect(): 800 ms delay; password "wrong" / "...wrong" (or unknown SSID / empty
 *    password on a secure AP) -> WIFI_ST_FAILED for never-connected creds;
 *  - `wifi drop` -> CONNECTING, reconnect with back-off 1 s doubling to 60 s,
 *    forever for saved / previously working credentials;
 *  - simulated NVS (namespace box3_wifi) in <sim dir>/nvs_box3_wifi.txt; the
 *    password is stored XOR-obfuscated + hex ("pass_obf="), never plaintext.
 *    QC: this is obfuscation, not encryption (same as real NVS w/o encryption);
 *  - v2 (design §7/§10): no wifi.txt; wifi_init() with no NVS creds starts
 *    provisioning. wifi_prov_start() runs a real local HTTP portal on
 *    127.0.0.1:8732 (no DNS hijack on the host) -- see host_wifi_portal.c;
 *  - status.ip is network byte order; passwords appear only as *** in logs. */
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host_os.h"
#include "host_sim.h"
#include "sim_vfs.h"
#include "wifi.h"

#define WIFI_SIM_MAX_SCAN 20
#define WIFI_SIM_MAX_APS 64
#define CONNECT_DELAY_MS 800
#define SCAN_DELAY_MS 600
#define BACKOFF_MIN_MS 1000
#define BACKOFF_MAX_MS 60000
#define NEW_CRED_RETRIES 3

static const uint8_t k_obf[] = "box3_wifi:sim-nvs-obfuscation";

static CRITICAL_SECTION s_lock;
static bool s_inited;
static bool s_enabled;
static wifi_status_t s_st;
static volatile LONG s_seq;

static wifi_ap_t s_aps[WIFI_SIM_MAX_APS];
static int s_ap_count;
static wifi_ap_t s_scan[WIFI_SIM_MAX_SCAN];
static int s_scan_count;
static bool s_scanning;
static uint64_t s_scan_due;
static wifi_state_t s_state_before_scan;

static char s_ssid[33];
static char s_pass[65];
static bool s_have_target;
static bool s_known_good; /* saved or connected once: retry forever */
static bool s_attempting;
static uint64_t s_attempt_due;
static int s_retries;
static int s_backoff;
static HANDLE s_thread;

void host_wifi_bump(void) { InterlockedIncrement(&s_seq); }
static void bump(void) { host_wifi_bump(); }

/* Simulated auth failure: "wrong", or (portal needs 8-63 chars) anything ending in "wrong". */
static bool host_wifi_pass_is_wrong(const char *p)
{
    size_t n = strlen(p);
    return n >= 5 && strcmp(p + n - 5, "wrong") == 0;
}

static void st_set(wifi_state_t st, const char *ssid, int8_t rssi, uint32_t ip)
{
    char tmp[33];
    snprintf(tmp, sizeof(tmp), "%s", ssid ? ssid : "");
    s_st.state = st;
    memcpy(s_st.ssid, tmp, sizeof(tmp));
    s_st.rssi = rssi;
    s_st.ip = ip;
    bump();
}

static void zero(void *p, size_t n) { volatile unsigned char *v = p; while (n--) *v++ = 0; }

static void path_in_dir(char *out, size_t cap, const char *name)
{
    snprintf(out, cap, "%s/%s", host_sim_dir(), name);
}

/* ---------- AP table (tiny JSON reader: [{"ssid":"x","rssi":-50,"secure":1},...]) ---------- */
static const char *skip_ws(const char *p) { while (*p && isspace((unsigned char)*p)) p++; return p; }

static int cmp_rssi(const void *a, const void *b)
{
    return ((const wifi_ap_t *)b)->rssi - ((const wifi_ap_t *)a)->rssi;
}

static int parse_aps(const char *js, wifi_ap_t *out, int max)
{
    int n = 0;
    const char *p = skip_ws(js);
    if (*p != '[') return -1;
    p++;
    while (*p) {
        p = skip_ws(p);
        if (*p == ']') break;
        if (*p == ',') { p++; continue; }
        if (*p != '{') return -1;
        wifi_ap_t ap = { 0 };
        ap.secure = 1;
        bool have_ssid = false;
        p++;
        while (*p && *p != '}') {
            p = skip_ws(p);
            if (*p == ',') { p++; continue; }
            if (*p != '"') return -1;
            const char *k = ++p;
            while (*p && *p != '"') p++;
            size_t kl = (size_t)(p - k);
            if (*p) p++;
            p = skip_ws(p);
            if (*p != ':') return -1;
            p = skip_ws(p + 1);
            if (*p == '"') {
                const char *v = ++p;
                while (*p && *p != '"') { if (*p == '\\' && p[1]) p++; p++; }
                size_t vl = (size_t)(p - v);
                if (*p) p++;
                if (kl == 4 && !strncmp(k, "ssid", 4)) {
                    if (vl > 32) vl = 32;
                    memcpy(ap.ssid, v, vl);
                    ap.ssid[vl] = 0;
                    have_ssid = true;
                }
            } else {
                char *end;
                long v = strtol(p, &end, 10);
                if (end == p) { /* true/false */
                    if (!strncmp(p, "true", 4)) { v = 1; end = (char *)p + 4; }
                    else if (!strncmp(p, "false", 5)) { v = 0; end = (char *)p + 5; }
                    else return -1;
                }
                p = end;
                if (kl == 4 && !strncmp(k, "rssi", 4)) ap.rssi = (int8_t)(v < -127 ? -127 : v > 0 ? 0 : v);
                else if (kl == 6 && !strncmp(k, "secure", 6)) ap.secure = v ? 1 : 0;
            }
        }
        if (*p == '}') p++;
        if (!have_ssid || !ap.ssid[0]) continue;
        int dup = -1;
        for (int i = 0; i < n; i++) if (!strcmp(out[i].ssid, ap.ssid)) dup = i;
        if (dup >= 0) { if (ap.rssi > out[dup].rssi) out[dup] = ap; continue; }
        if (n < max) out[n++] = ap;
    }
    qsort(out, (size_t)n, sizeof(*out), cmp_rssi);
    return n;
}

static char *slurp(const char *path, size_t *len_out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 1 << 20) { fclose(f); return NULL; }
    char *b = malloc((size_t)n + 1);
    if (!b) { fclose(f); return NULL; }
    size_t r = fread(b, 1, (size_t)n, f);
    fclose(f);
    b[r] = 0;
    if (len_out) *len_out = r;
    return b;
}

/* `wifi aps <json>`: inline JSON array, or a path (relative to the sim dir). */
int host_wifi_set_aps(const char *arg)
{
    char *buf = NULL;
    const char *js = arg;
    while (js && isspace((unsigned char)*js)) js++;
    if (!js || !*js) return -1;
    if (*js != '[') {
        char path[MAX_PATH];
        /* Absolute path: POSIX "/..." or a Windows "C:\..." drive path. The
           startup default is <sim dir>/wifi_aps.json, which is drive-based on
           Windows; treating it as relative looked it up a second time and made
           the initial AP table unreadable there. */
        if (js[0] == '/' || (isalpha((unsigned char)js[0]) && js[1] == ':')) snprintf(path, sizeof(path), "%s", js);
        else path_in_dir(path, sizeof(path), js);
        buf = slurp(path, NULL);
        if (!buf) { printf("wifi: aps file %s not readable\n", js); return -1; }
        js = buf;
    }
    wifi_ap_t tmp[WIFI_SIM_MAX_APS];
    int n = parse_aps(js, tmp, WIFI_SIM_MAX_APS);
    free(buf);
    if (n < 0) { printf("wifi: aps JSON rejected\n"); return -1; }
    EnterCriticalSection(&s_lock);
    memcpy(s_aps, tmp, sizeof(tmp[0]) * (size_t)n);
    s_ap_count = n;
    LeaveCriticalSection(&s_lock);
    printf("wifi: AP table %d entries\n", n);
    return n;
}

static const wifi_ap_t *find_ap_locked(const char *ssid)
{
    for (int i = 0; i < s_ap_count; i++) if (!strcmp(s_aps[i].ssid, ssid)) return &s_aps[i];
    return NULL;
}

/* ---------- simulated NVS (namespace box3_wifi) ---------- */
static void nvs_path(char *out, size_t cap) { path_in_dir(out, cap, "nvs_box3_wifi.txt"); }

static esp_err_t store_save(const char *ssid, const char *pass)
{
    char path[MAX_PATH];
    nvs_path(path, sizeof(path));
    FILE *f = fopen(path, "wb");
    if (!f) return ESP_FAIL;
    fprintf(f, "ns=box3_wifi\nssid=%s\npass_obf=", ssid);
    for (size_t i = 0; pass[i]; i++)
        fprintf(f, "%02x", (unsigned char)pass[i] ^ k_obf[i % (sizeof(k_obf) - 1)]);
    fprintf(f, "\n");
    fclose(f);
    return ESP_OK;
}

static bool store_load(char ssid[33], char pass[65])
{
    char path[MAX_PATH];
    nvs_path(path, sizeof(path));
    char *b = slurp(path, NULL);
    if (!b) return false;
    bool ok = false;
    ssid[0] = pass[0] = 0;
    char *save = NULL;
    for (char *ln = host_strtok_r(b, "\r\n", &save); ln; ln = host_strtok_r(NULL, "\r\n", &save)) {
        if (!strncmp(ln, "ssid=", 5)) { snprintf(ssid, 33, "%s", ln + 5); ok = ssid[0] != 0; }
        else if (!strncmp(ln, "pass_obf=", 9)) {
            const char *h = ln + 9;
            size_t i = 0;
            for (; h[0] && h[1] && i < 64; h += 2, i++) {
                unsigned v;
                if (sscanf(h, "%2x", &v) != 1) break;
                pass[i] = (char)(v ^ k_obf[i % (sizeof(k_obf) - 1)]);
            }
            pass[i] = 0;
        }
    }
    zero(b, strlen(b));
    free(b);
    return ok;
}

static void store_erase(void)
{
    char path[MAX_PATH];
    nvs_path(path, sizeof(path));
    DeleteFileA(path);
}

/* ---------- worker ---------- */
static uint64_t now_ms(void) { return GetTickCount64(); }

static uint32_t fake_ip(const char *ssid)
{
    unsigned h = 0;
    for (const char *p = ssid; *p; p++) h = h * 31u + (unsigned char)*p;
    const uint8_t host = (uint8_t)(10 + h % 200);
    /* network byte order: 192.168.4.x laid out as bytes in memory */
    uint8_t b[4] = { 192, 168, 4, host };
    uint32_t ip;
    memcpy(&ip, b, 4);
    return ip;
}

static void schedule_retry_locked(void)
{
    s_attempting = true;
    s_attempt_due = now_ms() + (uint64_t)s_backoff;
    printf("wifi: reconnect \"%s\" in %d ms\n", s_ssid, s_backoff);
    s_backoff = s_backoff * 2 > BACKOFF_MAX_MS ? BACKOFF_MAX_MS : s_backoff * 2;
}

static void resolve_attempt_locked(void)
{
    const wifi_ap_t *ap = find_ap_locked(s_ssid);
    bool auth_ok = ap && !host_wifi_pass_is_wrong(s_pass) && !(ap->secure && !s_pass[0]);
    if (auth_ok) {
        s_attempting = false;
        s_known_good = true;
        s_retries = 0;
        s_backoff = BACKOFF_MIN_MS;
        st_set(WIFI_ST_CONNECTED, s_ssid, ap->rssi, fake_ip(s_ssid));
        printf("wifi: connected \"%s\" rssi=%d\n", s_ssid, ap->rssi);
        return;
    }
    const bool bad_pass = ap != NULL; /* AP present but auth failed */
    if (s_known_good && !(bad_pass && host_wifi_pass_is_wrong(s_pass))) {
        schedule_retry_locked();
        return;
    }
    if (!bad_pass && ++s_retries < NEW_CRED_RETRIES) {
        schedule_retry_locked();
        return;
    }
    s_attempting = false;
    st_set(WIFI_ST_FAILED, s_ssid, 0, 0);
    printf("wifi: connect \"%s\" FAILED (%s)\n", s_ssid, bad_pass ? "auth" : "no AP");
}

void host_wifi_prov_tick(void);
void host_wifi_portal_init(void);

static DWORD WINAPI wifi_proc(LPVOID arg)
{
    (void)arg;
    while (!host_sim_should_quit()) {
        EnterCriticalSection(&s_lock);
        const uint64_t t = now_ms();
        if (s_enabled && s_scanning && t >= s_scan_due) {
            s_scanning = false;
            s_scan_count = s_ap_count < WIFI_SIM_MAX_SCAN ? s_ap_count : WIFI_SIM_MAX_SCAN;
            memcpy(s_scan, s_aps, sizeof(s_scan[0]) * (size_t)s_scan_count);
            if (s_st.state == WIFI_ST_SCANNING) st_set(s_state_before_scan, s_st.ssid, s_st.rssi, s_st.ip);
            else bump();
            printf("wifi: scan done, %d APs\n", s_scan_count);
        }
        if (s_enabled && s_attempting && t >= s_attempt_due && !s_scanning) {
            if (s_st.state != WIFI_ST_CONNECTING) st_set(WIFI_ST_CONNECTING, s_ssid, 0, 0);
            s_attempt_due = 0;
            LeaveCriticalSection(&s_lock);
            Sleep(CONNECT_DELAY_MS);
            EnterCriticalSection(&s_lock);
            if (s_enabled && s_attempting) resolve_attempt_locked();
        }
        LeaveCriticalSection(&s_lock);
        host_wifi_prov_tick();
        Sleep(20);
    }
    return 0;
}

/* ---------- frozen API ---------- */
static void start_connect_locked(const char *ssid, const char *pass)
{
    snprintf(s_ssid, sizeof(s_ssid), "%s", ssid);
    snprintf(s_pass, sizeof(s_pass), "%s", pass ? pass : "");
    s_have_target = true;
    s_retries = 0;
    s_backoff = BACKOFF_MIN_MS;
    s_attempting = true;
    s_attempt_due = now_ms();
    st_set(WIFI_ST_CONNECTING, s_ssid, 0, 0);
}

esp_err_t wifi_control_start(void);

esp_err_t wifi_init(void)
{
    if (s_inited) return ESP_OK;
    InitializeCriticalSection(&s_lock);
    s_inited = true;
    if (wifi_control_start() != ESP_OK) return ESP_ERR_NO_MEM;
    s_enabled = true;
    char path[MAX_PATH];
    path_in_dir(path, sizeof(path), "wifi_aps.json");
    const char *env = getenv("BX3_WIFI_APS");
    host_wifi_set_aps(env && *env ? env : path);
    EnterCriticalSection(&s_lock);
    st_set(WIFI_ST_IDLE, "", 0, 0);
    char ssid[33] = "", pass[65] = "";
    if (store_load(ssid, pass)) {
        printf("wifi: NVS box3_wifi has \"%s\" (pass=***), auto-connect\n", ssid);
        start_connect_locked(ssid, pass);
        s_known_good = true;
    }
    const bool have = ssid[0] != 0 && store_load(ssid, pass);
    zero(pass, sizeof(pass));
    LeaveCriticalSection(&s_lock);
    s_thread = CreateThread(NULL, 0, wifi_proc, NULL, 0, NULL);
    host_wifi_portal_init();
    if (!have) {
        printf("wifi: no stored credentials -> provisioning\n");
        wifi_prov_start();
    }
    return s_thread ? ESP_OK : ESP_FAIL;
}

esp_err_t wifi_set_enabled(bool on)
{
    if (!s_inited) return ESP_ERR_INVALID_STATE;
    EnterCriticalSection(&s_lock);
    if (on != s_enabled) {
        s_enabled = on;
        s_scanning = false;
        if (!on) {
            s_attempting = false;
            st_set(WIFI_ST_OFF, "", 0, 0);
        } else {
            st_set(WIFI_ST_IDLE, "", 0, 0);
            if (s_have_target) {
                s_attempting = true;
                s_attempt_due = now_ms();
                s_backoff = BACKOFF_MIN_MS;
            }
        }
        printf("wifi: %s\n", on ? "enabled" : "disabled");
    }
    LeaveCriticalSection(&s_lock);
    return ESP_OK;
}

esp_err_t wifi_scan_start(void)
{
    if (!s_inited) return ESP_ERR_INVALID_STATE;
    EnterCriticalSection(&s_lock);
    esp_err_t err = ESP_OK;
    if (!s_enabled) err = ESP_ERR_INVALID_STATE;
    else if (!s_scanning) {
        s_scanning = true;
        s_scan_due = now_ms() + SCAN_DELAY_MS;
        if (s_st.state == WIFI_ST_IDLE || s_st.state == WIFI_ST_FAILED) {
            s_state_before_scan = s_st.state;
            st_set(WIFI_ST_SCANNING, s_st.ssid, s_st.rssi, s_st.ip);
        }
    }
    LeaveCriticalSection(&s_lock);
    return err;
}

int wifi_scan_results(wifi_ap_t *out, int max)
{
    if (!s_inited || !out || max <= 0) return 0;
    EnterCriticalSection(&s_lock);
    int n = s_scan_count < max ? s_scan_count : max;
    memcpy(out, s_scan, sizeof(*out) * (size_t)n);
    LeaveCriticalSection(&s_lock);
    return n;
}

esp_err_t wifi_connect(const char *ssid, const char *pass, bool save)
{
    if (!s_inited) return ESP_ERR_INVALID_STATE;
    if (!ssid || !ssid[0] || strlen(ssid) > 32 || (pass && strlen(pass) > 64)) return ESP_ERR_INVALID_ARG;
    EnterCriticalSection(&s_lock);
    esp_err_t err = ESP_OK;
    if (save) err = store_save(ssid, pass ? pass : "");
    s_known_good = false;
    printf("wifi: connect \"%s\" pass=%s save=%d\n", ssid, pass && pass[0] ? "***" : "(open)", save);
    if (s_enabled) start_connect_locked(ssid, pass);
    else {
        snprintf(s_ssid, sizeof(s_ssid), "%s", ssid);
        snprintf(s_pass, sizeof(s_pass), "%s", pass ? pass : "");
        s_have_target = true;
    }
    LeaveCriticalSection(&s_lock);
    return err;
}

esp_err_t wifi_forget(void)
{
    if (!s_inited) return ESP_ERR_INVALID_STATE;
    EnterCriticalSection(&s_lock);
    s_attempting = false;
    s_have_target = false;
    s_known_good = false;
    zero(s_pass, sizeof(s_pass));
    s_ssid[0] = 0;
    store_erase();
    if (s_enabled) st_set(WIFI_ST_IDLE, "", 0, 0);
    LeaveCriticalSection(&s_lock);
    printf("wifi: network forgotten\n");
    return ESP_OK;
}

void wifi_get_status(wifi_status_t *out)
{
    if (!out) return;
    if (!s_inited) { memset(out, 0, sizeof(*out)); return; }
    EnterCriticalSection(&s_lock);
    *out = s_st;
    LeaveCriticalSection(&s_lock);
}

uint32_t wifi_status_seq(void) { return (uint32_t)InterlockedCompareExchange(&s_seq, 0, 0); }

/* ---------- sim-only hooks (sim_main.c) ---------- */
void host_wifi_drop(void)
{
    if (!s_inited) return;
    EnterCriticalSection(&s_lock);
    if (s_st.state == WIFI_ST_CONNECTED) {
        printf("wifi: link dropped (sim)\n");
        st_set(WIFI_ST_CONNECTING, s_ssid, 0, 0);
        s_backoff = BACKOFF_MIN_MS;
        schedule_retry_locked();
    }
    LeaveCriticalSection(&s_lock);
}

void host_wifi_set_rssi(int rssi)
{
    if (!s_inited) return;
    if (rssi > 0) rssi = 0;
    if (rssi < -127) rssi = -127;
    EnterCriticalSection(&s_lock);
    for (int i = 0; i < s_ap_count; i++)
        if (!strcmp(s_aps[i].ssid, s_ssid)) s_aps[i].rssi = (int8_t)rssi;
    qsort(s_aps, (size_t)s_ap_count, sizeof(s_aps[0]), cmp_rssi);
    if (s_st.state == WIFI_ST_CONNECTED) { s_st.rssi = (int8_t)rssi; bump(); }
    LeaveCriticalSection(&s_lock);
}

/* 0 = no icon/OFF ... 3 bars; used by the frame.bin flags. */
int host_wifi_bars(const wifi_status_t *st)
{
    if (st->state != WIFI_ST_CONNECTED) return 0;
    if (st->rssi >= -60) return 3;
    if (st->rssi >= -72) return 2;
    return 1;
}

/* `wifi status`: <sim dir>/wifi_status.json, never contains the password. */
int host_wifi_portal_open(void);
void host_wifi_dump_status(void)
{
    wifi_status_t st;
    wifi_get_status(&st);
    wifi_ap_t aps[WIFI_SIM_MAX_SCAN];
    int n = wifi_scan_results(aps, WIFI_SIM_MAX_SCAN);
    char path[MAX_PATH], tmp[MAX_PATH];
    path_in_dir(path, sizeof(path), "wifi_status.json");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    const uint8_t *ip = (const uint8_t *)&st.ip;
    fprintf(f, "{\"state\":%d,\"ssid\":\"%s\",\"rssi\":%d,\"ip\":\"%u.%u.%u.%u\",\"ip_raw\":%u,\"seq\":%u,\"scan\":[",
            (int)st.state, st.ssid, st.rssi, ip[0], ip[1], ip[2], ip[3], (unsigned)st.ip, (unsigned)wifi_status_seq());
    for (int i = 0; i < n; i++)
        fprintf(f, "%s{\"ssid\":\"%s\",\"rssi\":%d,\"secure\":%d}", i ? "," : "", aps[i].ssid, aps[i].rssi, aps[i].secure);
    wifi_prov_status_t ps;
    wifi_prov_get_status(&ps);
    /* ap_pass is screen-only: never written to files */
    fprintf(f, "],\"prov\":{\"state\":%d,\"ap_ssid\":\"%s\",\"ap_pass_len\":%u,\"target_ssid\":\"%s\",\"seconds_left\":%u,\"clients\":%u,\"portal_open\":%d}}\n",
            (int)ps.state, ps.ap_ssid, (unsigned)strlen(ps.ap_pass), ps.target_ssid, (unsigned)ps.seconds_left,
            (unsigned)ps.clients, host_wifi_portal_open());
    fclose(f);
    MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING);
}

/* ---------- helpers for host_wifi_portal.c ---------- */
/* Simulated portal attempt: 1 = auth ok, 0 = wrong password, -1 = AP not found. */
int host_wifi_probe_creds(const char *ssid, const char *pass)
{
    EnterCriticalSection(&s_lock);
    const wifi_ap_t *ap = find_ap_locked(ssid);
    int r = !ap ? -1 : (!host_wifi_pass_is_wrong(pass) && !(ap->secure && !pass[0])) ? 1 : 0;
    LeaveCriticalSection(&s_lock);
    return r;
}

/* Portal success: save to NVS and switch STA to the new network (APSTA kept the old one until now). */
void host_wifi_adopt(const char *ssid, const char *pass)
{
    EnterCriticalSection(&s_lock);
    store_save(ssid, pass);
    snprintf(s_ssid, sizeof(s_ssid), "%s", ssid);
    snprintf(s_pass, sizeof(s_pass), "%s", pass);
    s_have_target = true;
    s_known_good = true;
    s_attempting = false;
    s_retries = 0;
    s_backoff = BACKOFF_MIN_MS;
    const wifi_ap_t *ap = find_ap_locked(ssid);
    st_set(WIFI_ST_CONNECTED, ssid, ap ? ap->rssi : -60, fake_ip(ssid));
    LeaveCriticalSection(&s_lock);
    printf("wifi: portal creds for \"%s\" (pass=***) saved to NVS, connected\n", ssid);
}

int host_wifi_ap_snapshot(wifi_ap_t *out, int max)
{
    EnterCriticalSection(&s_lock);
    int n = s_ap_count < max ? s_ap_count : max;
    memcpy(out, s_aps, sizeof(*out) * (size_t)n);
    LeaveCriticalSection(&s_lock);
    return n;
}
