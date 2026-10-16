/* SoftAP + captive-portal provisioning lifecycle (design v2 §2, §6).
 * One worker task per AP session drives the countdown, the 15 s connect
 * timeout, and shutdown. After STA connects the portal stays up (at least two
 * minutes) so the phone can still submit an API key. HTTP handlers never
 * stop the server themselves; they only set flags for the worker. */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_random.h"
#include "esp_mac.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "wifi_priv.h"

static const char *TAG = "wifi_prov";

#define TICK_MS            200
#define CONNECT_TIMEOUT_MS 15000
/* After STA connects, keep the portal up so the phone can still POST the
 * API key. At least this long, or the remainder of the session countdown. */
#define KEY_SUBMIT_MS      120000
#define MAX_BAD_SUBMITS    5

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static wifi_prov_status_t s_st = { .state = WIFI_PROV_OFF };
static SemaphoreHandle_t s_lock;          /* serialises start/stop */
static esp_netif_t *s_ap_netif;
static TaskHandle_t s_task;
static volatile bool s_active, s_stop_req;
static volatile wifi_prov_state_t s_stop_as;  /* final state for a worker-initiated stop */
static char s_token[WIFI_PROV_TOKEN_LEN + 1];
static int64_t s_deadline_ms, s_connect_deadline_ms;
static int s_bad;
static bool s_evt_registered;

static int64_t now_ms(void) { return (int64_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

static void set_state(wifi_prov_state_t st)
{
    taskENTER_CRITICAL(&s_mux);
    s_st.state = st;
    taskEXIT_CRITICAL(&s_mux);
    wifi_priv_bump_seq();
}

void wifi_prov_get_status(wifi_prov_status_t *out)
{
    if (!out) return;
    taskENTER_CRITICAL(&s_mux);
    *out = s_st;
    taskEXIT_CRITICAL(&s_mux);
}

/* s_token is only read or written under s_mux, so a handler that copied it
 * cannot see a half-updated token while a session update runs. */
void wifi_prov_token_copy(char out[WIFI_PROV_TOKEN_LEN + 1])
{
    taskENTER_CRITICAL(&s_mux);
    memcpy(out, s_token, WIFI_PROV_TOKEN_LEN + 1);
    taskEXIT_CRITICAL(&s_mux);
}

bool wifi_prov_check_token(const char *tok)
{
    if (!s_active || !tok) return false;
    char cur[WIFI_PROV_TOKEN_LEN + 1];
    wifi_prov_token_copy(cur);                     /* short copy, no I/O inside the lock */
    bool ok = wifi_ct_streq(tok, cur, WIFI_PROV_TOKEN_LEN);
    wifi_secure_zero(cur, sizeof(cur));
    return ok;
}

static void on_ap_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)data;
    if (!s_active) return;
    taskENTER_CRITICAL(&s_mux);
    if (id == WIFI_EVENT_AP_STACONNECTED && s_st.clients < 255) s_st.clients++;
    else if (id == WIFI_EVENT_AP_STADISCONNECTED && s_st.clients > 0) s_st.clients--;
    if (s_st.state == WIFI_PROV_WAITING && s_st.clients) s_st.state = WIFI_PROV_CLIENT;
    else if (s_st.state == WIFI_PROV_CLIENT && !s_st.clients) s_st.state = WIFI_PROV_WAITING;
    taskEXIT_CRITICAL(&s_mux);
    wifi_priv_bump_seq();
}

static void fail_attempt(const char *why)
{
    ESP_LOGW(TAG, "attempt failed: %s", why);
    wifi_priv_restore_saved();               /* never keep unverified creds */
    set_state(WIFI_PROV_FAILED);
    if (++s_bad >= MAX_BAD_SUBMITS) {
        ESP_LOGW(TAG, "too many failed submissions, closing AP");
        /* The final state must mean "hotspot closed": FAILED means "AP still
           open for retry" to the UI and to GET /status. */
        s_stop_as = WIFI_PROV_OFF;
        s_stop_req = true;
    }
}

void wifi_prov_note_bad_submit(void)
{
    if (++s_bad >= MAX_BAD_SUBMITS) { s_stop_as = WIFI_PROV_OFF; s_stop_req = true; }
}

esp_err_t wifi_prov_submit(const char *ssid, const char *pass)
{
    if (!s_active) return ESP_ERR_INVALID_STATE;
    wifi_prov_status_t cur;
    wifi_prov_get_status(&cur);
    if (cur.state == WIFI_PROV_CONNECTING || cur.state == WIFI_PROV_DONE) return ESP_ERR_INVALID_STATE;
    taskENTER_CRITICAL(&s_mux);
    strlcpy(s_st.target_ssid, ssid, sizeof(s_st.target_ssid));
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "portal submit: \"%s\" (%s)", ssid, pass[0] ? "pass=***" : "open");
    esp_err_t err = wifi_connect(ssid, pass, false);   /* saved only on success */
    if (err != ESP_OK) { fail_attempt(esp_err_to_name(err)); return err; }
    s_connect_deadline_ms = now_ms() + CONNECT_TIMEOUT_MS;
    set_state(WIFI_PROV_CONNECTING);
    return ESP_OK;
}

/* ---------- AP bring-up / tear-down (call with s_lock held) ---------- */
static esp_err_t ap_up(void)
{
    if (!s_ap_netif) {
        s_ap_netif = esp_netif_create_default_wifi_ap();   /* 192.168.4.1/24, DHCP server */
        if (!s_ap_netif) return ESP_FAIL;
    }
    /* RFC 8910 captive-portal URI via DHCP option 114 (must be set while DHCPS stopped). */
    static char uri[] = "http://" WIFI_PROV_AP_IP "/";
    esp_netif_dhcps_stop(s_ap_netif);
    esp_err_t err = esp_netif_dhcps_option(s_ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI,
                                           uri, strlen(uri));
    if (err != ESP_OK) ESP_LOGW(TAG, "dhcps option 114: %s", esp_err_to_name(err));
    esp_netif_dhcps_start(s_ap_netif);

    if (!wifi_priv_started()) {
        err = wifi_set_enabled(true);
        if (err != ESP_OK) return err;
    }
    err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) return err;

    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    uint8_t raw[16];
    esp_fill_random(raw, 8);
    char pass[9];
    wifi_rand_ap_pass(raw, pass);
    esp_fill_random(raw, 16);
    char token[WIFI_PROV_TOKEN_LEN + 1];
    wifi_rand_token_hex(raw, token);
    wifi_secure_zero(raw, sizeof(raw));
    taskENTER_CRITICAL(&s_mux);
    memcpy(s_token, token, sizeof(s_token));
    taskEXIT_CRITICAL(&s_mux);
    wifi_secure_zero(token, sizeof(token));

    uint8_t ch = 1;
    wifi_ap_record_t cur;
    if (esp_wifi_sta_get_ap_info(&cur) == ESP_OK) ch = cur.primary;   /* AP must follow STA */

    wifi_config_t ap = { 0 };
    int n = snprintf((char *)ap.ap.ssid, sizeof(ap.ap.ssid), "%s%02X%02X",
                     CONFIG_WIFI_PROV_AP_PREFIX, mac[4], mac[5]);
    ap.ap.ssid_len = (uint8_t)(n > 32 ? 32 : n);
    memcpy(ap.ap.password, pass, 8);
    ap.ap.channel = ch;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.max_connection = CONFIG_WIFI_PROV_MAX_CLIENTS;
    ap.ap.pmf_cfg.required = false;
    err = esp_wifi_set_config(WIFI_IF_AP, &ap);

    taskENTER_CRITICAL(&s_mux);
    memset(&s_st, 0, sizeof(s_st));
    strlcpy(s_st.ap_ssid, (const char *)ap.ap.ssid, sizeof(s_st.ap_ssid));
    strlcpy(s_st.ap_pass, pass, sizeof(s_st.ap_pass));     /* screen only */
    s_st.state = WIFI_PROV_WAITING;
    s_st.seconds_left = CONFIG_WIFI_PROV_TIMEOUT_S;
    taskEXIT_CRITICAL(&s_mux);
    wifi_secure_zero(&ap, sizeof(ap));
    wifi_secure_zero(pass, sizeof(pass));
    if (err != ESP_OK) return err;
    ESP_LOGI(TAG, "AP \"%s\" up on ch %u (pass=***, token=***)", s_st.ap_ssid, ch);
    return ESP_OK;
}

static void ap_down_locked(wifi_prov_state_t final)
{
    if (!s_active) return;
    s_active = false;
    wifi_portal_stop();
    wifi_dns_stop();
    if (wifi_priv_started()) esp_wifi_set_mode(WIFI_MODE_STA);
    wifi_secure_zero(s_token, sizeof(s_token));
    taskENTER_CRITICAL(&s_mux);
    wifi_secure_zero(s_st.ap_pass, sizeof(s_st.ap_pass));
    s_st.state = final;
    s_st.seconds_left = 0;
    s_st.clients = 0;
    taskEXIT_CRITICAL(&s_mux);
    wifi_priv_bump_seq();
    ESP_LOGI(TAG, "AP down (state %d)", (int)final);
}

/* ---------- worker ---------- */
static void prov_task(void *arg)
{
    (void)arg;
    while (s_active) {
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));
        if (!s_active) break;
        int64_t t = now_ms();
        wifi_prov_status_t ps;
        wifi_prov_get_status(&ps);

        if (ps.state == WIFI_PROV_CONNECTING) {
            wifi_status_t ws;
            wifi_get_status(&ws);
            if (ws.state == WIFI_ST_CONNECTED && !strcmp(ws.ssid, ps.target_ssid)) {
                esp_err_t e = wifi_priv_save_target();
                if (e != ESP_OK) ESP_LOGW(TAG, "save creds: %s", esp_err_to_name(e));
                ESP_LOGI(TAG, "provisioned \"%s\"", ws.ssid);
                if (s_deadline_ms < t + KEY_SUBMIT_MS) s_deadline_ms = t + KEY_SUBMIT_MS;
                set_state(WIFI_PROV_DONE);
            } else if (ws.state == WIFI_ST_FAILED) {
                fail_attempt("sta failed");
            } else if (t >= s_connect_deadline_ms) {
                fail_attempt("timeout");
            }
        } else if (ps.state == WIFI_PROV_DONE) {
            /* Session clock, not a 3 s drop: the phone is still on this page
             * to submit the API key. Stop and the deadline still close the AP. */
            int64_t left = (s_deadline_ms - t + 999) / 1000;
            if (left <= 0) { s_stop_as = WIFI_PROV_DONE; s_stop_req = true; left = 0; }
            if (left != ps.seconds_left) {
                taskENTER_CRITICAL(&s_mux);
                s_st.seconds_left = (uint16_t)left;
                taskEXIT_CRITICAL(&s_mux);
                wifi_priv_bump_seq();
            }
        }

        if (ps.state != WIFI_PROV_DONE && ps.state != WIFI_PROV_CONNECTING) {
            int64_t left = (s_deadline_ms - t + 999) / 1000;
            if (left <= 0) { s_stop_as = WIFI_PROV_TIMEOUT; s_stop_req = true; left = 0; }
            if (left != ps.seconds_left) {
                taskENTER_CRITICAL(&s_mux);
                s_st.seconds_left = (uint16_t)left;
                taskEXIT_CRITICAL(&s_mux);
                wifi_priv_bump_seq();
            }
        }

        if (s_stop_req) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            ap_down_locked(s_stop_as);
            xSemaphoreGive(s_lock);
        }
    }
    s_task = NULL;
    vTaskDelete(NULL);
}

esp_err_t wifi_prov_start(void)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
        if (!s_lock) return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_active) {                           /* already up: reset the countdown */
        s_deadline_ms = now_ms() + CONFIG_WIFI_PROV_TIMEOUT_S * 1000LL;
        taskENTER_CRITICAL(&s_mux);
        s_st.seconds_left = CONFIG_WIFI_PROV_TIMEOUT_S;
        taskEXIT_CRITICAL(&s_mux);
        xSemaphoreGive(s_lock);
        wifi_priv_bump_seq();
        return ESP_OK;
    }
    while (s_task) {                          /* previous worker still exiting */
        xSemaphoreGive(s_lock);
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
    if (!s_evt_registered) {
        esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_AP_STACONNECTED, on_ap_event, NULL, NULL);
        esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_AP_STADISCONNECTED, on_ap_event, NULL, NULL);
        s_evt_registered = true;
    }
    s_bad = 0;
    s_stop_req = false;
    esp_err_t err = ap_up();
    if (err == ESP_OK) {
        s_active = true;
        s_deadline_ms = now_ms() + CONFIG_WIFI_PROV_TIMEOUT_S * 1000LL;
        err = wifi_dns_start();
        if (err == ESP_OK) err = wifi_portal_start();
        if (err == ESP_OK &&
            xTaskCreate(prov_task, "wifi_prov", 3072, NULL, 4, &s_task) != pdPASS)
            err = ESP_ERR_NO_MEM;
        if (err != ESP_OK) ap_down_locked(WIFI_PROV_OFF);
    } else {
        if (wifi_priv_started()) esp_wifi_set_mode(WIFI_MODE_STA);
        wifi_secure_zero(s_token, sizeof(s_token));
        taskENTER_CRITICAL(&s_mux);
        memset(&s_st, 0, sizeof(s_st));
        taskEXIT_CRITICAL(&s_mux);
    }
    xSemaphoreGive(s_lock);
    wifi_priv_bump_seq();
    if (err != ESP_OK) ESP_LOGE(TAG, "start: %s", esp_err_to_name(err));
    return err;
}

/* Rotate the session token without touching the AP, its password or its
 * connected clients: same AP, new token, countdown restarted. With no AP up
 * there is nothing to rotate, so this is a normal new session. Called from the
 * wifi worker (WIFI_CMD_PROV_NEW_SESSION), never from the UI thread. The
 * session is also made visible again: a session that already succeeded (DONE)
 * stops being a provisioning view on the screen while its hotspot stays up for
 * the API-key window, and only this call can bring the credentials back. */
esp_err_t wifi_prov_new_session(void)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
        if (!s_lock) return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_active) {
        xSemaphoreGive(s_lock);
        return wifi_prov_start();
    }
    uint8_t raw[16];
    char token[WIFI_PROV_TOKEN_LEN + 1];
    esp_fill_random(raw, sizeof(raw));
    wifi_rand_token_hex(raw, token);
    wifi_secure_zero(raw, sizeof(raw));
    taskENTER_CRITICAL(&s_mux);                 /* publish: old token stops matching here */
    memcpy(s_token, token, sizeof(s_token));
    taskEXIT_CRITICAL(&s_mux);
    wifi_secure_zero(token, sizeof(token));
    s_bad = 0;                                  /* the new session gets a fresh submit budget */
    s_stop_req = false;                         /* and must not inherit a pending close */
    s_deadline_ms = now_ms() + CONFIG_WIFI_PROV_TIMEOUT_S * 1000LL;
    taskENTER_CRITICAL(&s_mux);
    s_st.seconds_left = CONFIG_WIFI_PROV_TIMEOUT_S;
    if (s_st.state != WIFI_PROV_CONNECTING)     /* don't disturb an in-flight connect */
        s_st.state = s_st.clients ? WIFI_PROV_CLIENT : WIFI_PROV_WAITING;
    taskEXIT_CRITICAL(&s_mux);
    xSemaphoreGive(s_lock);
    wifi_priv_bump_seq();
    ESP_LOGI(TAG, "portal session token rotated (token=***)");
    return ESP_OK;
}

esp_err_t wifi_prov_stop(void)
{
    if (!s_lock) return ESP_OK;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    wifi_prov_status_t ps;
    wifi_prov_get_status(&ps);
    if (s_active && ps.state == WIFI_PROV_CONNECTING) wifi_priv_restore_saved();
    ap_down_locked(WIFI_PROV_OFF);
    xSemaphoreGive(s_lock);
    return ESP_OK;
}
