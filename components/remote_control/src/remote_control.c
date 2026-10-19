#include "remote_control.h"
#include "remote_protocol.h"
#include "resource_guard.h"
#include "media.h"
#include "voice_control.h"
#include "plan_monitor.h"
#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define REMOTE_PORT 8080
static SemaphoreHandle_t lock;
static TaskHandle_t worker;
static remote_status_t status;
static uint32_t generation;
static char token[33];
static unsigned bad_pins;
static int64_t locked_until;
static httpd_handle_t server;
extern const char remote_html_start[] asm("_binary_remote_html_start");
extern const char remote_html_end[] asm("_binary_remote_html_end");

static bool interface_host(const char *key, char *host, size_t cap)
{
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey(key);
    esp_netif_ip_info_t ip;
    if (!netif || !esp_netif_is_netif_up(netif) ||
        esp_netif_get_ip_info(netif, &ip) != ESP_OK || !ip.ip.addr) return false;
    snprintf(host, cap, IPSTR ":%d", IP2STR(&ip.ip), REMOTE_PORT);
    return true;
}

/* Numeric local Host only prevents DNS rebinding. No CORS; a browser Origin,
   when present, must exactly match the same http://Host. Both AP and STA work. */
static bool host_allowed(httpd_req_t *req)
{
    char host[48], expected[48], origin[64], same[64];
    if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK) return false;
    bool ok = (interface_host("WIFI_STA_DEF", expected, sizeof(expected)) && strcmp(host, expected) == 0) ||
              (interface_host("WIFI_AP_DEF", expected, sizeof(expected)) && strcmp(host, expected) == 0);
    if (!ok) return false;
    if (httpd_req_get_hdr_value_len(req, "Origin")) {
        snprintf(same, sizeof(same), "http://%s", host);
        if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) != ESP_OK || strcmp(origin, same))
            return false;
    }
    return true;
}

static esp_err_t reply(httpd_req_t *req, const char *code, const char *body)
{
    httpd_resp_set_status(req, code);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    bool close = code[0] == '4' || code[0] == '5';
    if (close) httpd_resp_set_hdr(req, "Connection", "close");
    esp_err_t err = httpd_resp_sendstr(req, body);
    /* Do not reuse a socket with an unread/rejected request body. */
    return close ? ESP_FAIL : err;
}

/* Called while lock is held, including immediately before mutations. */
static bool authorized(httpd_req_t *req)
{
    char auth[48];
    return status.enabled && status.running && status.paired &&
        httpd_req_get_hdr_value_str(req, "Authorization", auth, sizeof(auth)) == ESP_OK &&
        strlen(auth) == 39 && memcmp(auth, "Bearer ", 7) == 0 && remote_equal(auth + 7, token, 32);
}

static esp_err_t body_read(httpd_req_t *req, char *body, size_t cap)
{
    if (req->content_len == 0 || req->content_len >= cap) return ESP_ERR_INVALID_SIZE;
    size_t got = 0;
    const int64_t deadline = esp_timer_get_time() + 2000000;
    while (got < req->content_len) {
        if (esp_timer_get_time() >= deadline) return ESP_ERR_TIMEOUT;
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n <= 0) return ESP_ERR_TIMEOUT;
        got += (size_t)n;
    }
    body[got] = 0;
    return ESP_OK;
}

static esp_err_t root(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req, "403 Forbidden", "{\"error\":\"host\"}");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
    httpd_resp_set_hdr(req, "Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; img-src 'self' data:; frame-ancestors 'none'; base-uri 'none'; form-action 'self'");
    return httpd_resp_send(req, remote_html_start, remote_html_end - remote_html_start - 1);
}

static esp_err_t pair(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req, "403 Forbidden", "{\"error\":\"host\"}");
    char body[8];
    if (body_read(req, body, sizeof(body)) != ESP_OK || req->content_len != 6)
        return reply(req, "400 Bad Request", "{\"error\":\"six_digits_required\"}");
    xSemaphoreTake(lock, portMAX_DELAY);
    int64_t now = esp_timer_get_time();
    const char *code = "403 Forbidden", *error = "{\"error\":\"wrong_pin\"}";
    char response[64];
    /* A zero PIN means no session is ready to pair: enable() clears the PIN and
       token before the worker has swapped the listener, so an all-zero body must
       never compare equal to the stored code. */
    if (!status.enabled || !status.running || status.paired || status.pin[0] == 0) {
        code = "409 Conflict"; error = "{\"error\":\"restart_remote_on_device\"}";
    } else if (locked_until > now) {
        code = "429 Too Many Requests"; error = "{\"error\":\"retry_after_60_seconds\"}";
    } else if (remote_equal(body, status.pin, 6)) {
        status.paired = true;
        memset(status.pin, 0, sizeof(status.pin));
        snprintf(response, sizeof(response), "{\"token\":\"%s\"}", token);
        code = "200 OK"; error = response;
    } else if (++bad_pins >= 5) {
        bad_pins = 0;
        locked_until = now + 60000000;
        code = "429 Too Many Requests"; error = "{\"error\":\"retry_after_60_seconds\"}";
    }
    memset(body, 0, sizeof(body));
    xSemaphoreGive(lock);
    return reply(req, code, error);
}

static esp_err_t snapshot(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req, "403 Forbidden", "{\"error\":\"host\"}");
    xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = authorized(req);
    xSemaphoreGive(lock);
    if (!ok) return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    media_audio_info_t audio;
    voice_status_t voice;
    media_camera_info_t camera;
    media_audio_info(&audio);
    voice_control_status(&voice);
    media_camera_info(&camera);
    char json[512];
    /* Only numeric/boolean fields: no unescaped SD names, SSIDs or credentials. */
    snprintf(json, sizeof(json),
        "{\"state\":%d,\"track\":%d,\"tracks\":%d,\"position_ms\":%d,\"duration_ms\":%d,"
        "\"volume\":%d,\"sd_ready\":%s,\"voice_enabled\":%s,\"voice_state\":%d,\"voice_error\":%d,"
        "\"camera_ready\":%s,\"last_command\":%d,\"capture_busy\":%s,\"capture_count\":%d,\"capture_seq\":%lu,\"capture_error\":%d}",
        audio.state, audio.count ? audio.index + 1 : 0, audio.count, audio.position_ms, audio.duration_ms,
        media_audio_volume(), media_sd_ready() ? "true" : "false", voice.enabled ? "true" : "false",
        voice.state, (int)voice.error, camera_state() == CAMERA_STATE_STREAMING ? "true" : "false", voice.last_command, camera.busy ? "true" : "false", camera.count,
        (unsigned long)camera.seq, (int)camera.error);
    return reply(req, "200 OK", json);
}

static esp_err_t command(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req, "403 Forbidden", "{\"error\":\"host\"}");
    /* Reject unauthenticated bodies before reading them, then recheck at commit. */
    xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = authorized(req);
    xSemaphoreGive(lock);
    if (!ok) return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    char body[32];
    esp_err_t err = body_read(req, body, sizeof(body));
    if (err != ESP_OK) return reply(req, "400 Bad Request", "{\"error\":\"invalid_body\"}");
    int value = 0;
    remote_command_t cmd = remote_parse(body, req->content_len, &value);
    if (cmd == REMOTE_INVALID) return reply(req, "400 Bad Request", "{\"error\":\"unknown_command\"}");
    xSemaphoreTake(lock, portMAX_DELAY);
    if (!authorized(req)) {
        xSemaphoreGive(lock);
        return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    }
    bool accepted = false;
    switch (cmd) {
    case REMOTE_PLAY: accepted = media_audio_control(MEDIA_AUDIO_PLAY); break;
    case REMOTE_PAUSE: accepted = media_audio_control(MEDIA_AUDIO_PAUSE); break;
    case REMOTE_NEXT: accepted = media_audio_control(MEDIA_AUDIO_NEXT); break;
    case REMOTE_PREVIOUS: accepted = media_audio_control(MEDIA_AUDIO_PREV); break;
    case REMOTE_VOLUME: media_audio_set_volume(value); accepted = true; break;
    case REMOTE_VOICE_ON: accepted = voice_control_enable(true) == ESP_OK; break;
    case REMOTE_VOICE_OFF: accepted = voice_control_enable(false) == ESP_OK; break;
    case REMOTE_CAPTURE: accepted = media_camera_capture() == ESP_OK; break;
    case REMOTE_INVALID: break;
    }
    xSemaphoreGive(lock);
    return accepted ? reply(req, "202 Accepted", "{\"accepted\":true}") :
                      reply(req, "409 Conflict", "{\"error\":\"not_ready_or_busy\"}");
}

/* New subscription providers use this same paired configuration surface. */
typedef struct {
    const char *id, *name;
    void (*info)(plan_monitor_info_t *);
    esp_err_t (*set_key)(const char *, size_t);
    esp_err_t (*clear_key)(void);
} remote_plan_t;
static const remote_plan_t plans[] = {
    {PLAN_ID_OPENCODE_GO, "OpenCode Go", plan_monitor_info,
     plan_monitor_set_key, plan_monitor_clear_key},
};

static bool paired_request(httpd_req_t *req)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = authorized(req);
    xSemaphoreGive(lock);
    return ok;
}

static esp_err_t plan_list(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req, "403 Forbidden", "{\"error\":\"host\"}");
    if (!paired_request(req)) return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    cJSON *root = cJSON_CreateObject();
    cJSON *list = root ? cJSON_AddArrayToObject(root, "plans") : NULL;
    bool ok = list != NULL;
    for (size_t i = 0; ok && i < sizeof(plans) / sizeof(plans[0]); ++i) {
        plan_monitor_info_t info;
        plans[i].info(&info);
        cJSON *item = cJSON_CreateObject();
        if (!item) { ok = false; break; }
        if (!cJSON_AddItemToArray(list, item)) { cJSON_Delete(item); ok = false; break; }
        ok = cJSON_AddStringToObject(item, "id", plans[i].id) &&
             cJSON_AddStringToObject(item, "name", plans[i].name) &&
             cJSON_AddBoolToObject(item, "has_key", info.has_key) &&
             cJSON_AddBoolToObject(item, "key_pending", info.key_pending) &&
             cJSON_AddNumberToObject(item, "key_error", info.key_error) &&
             cJSON_AddBoolToObject(item, "busy", info.busy) &&
             cJSON_AddNumberToObject(item, "result", info.result);
    }
    /* No key or mask is serialized. A saved key is never read back to the phone. */
    char *body = ok ? cJSON_PrintUnformatted(root) : NULL;
    cJSON_Delete(root);
    if (!body) return reply(req, "503 Service Unavailable", "{\"error\":\"low_memory\"}");
    esp_err_t err = paired_request(req) ? reply(req, "200 OK", body) :
        reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    free(body);
    return err;
}

static const remote_plan_t *find_plan_action(const char *uri, bool *clear)
{
    for (size_t i = 0; i < sizeof(plans) / sizeof(plans[0]); ++i) {
        char path[96];
        snprintf(path, sizeof(path), "/api/plans/%s/key", plans[i].id);
        if (!strcmp(uri, path)) { *clear = false; return &plans[i]; }
        snprintf(path, sizeof(path), "/api/plans/%s/clear", plans[i].id);
        if (!strcmp(uri, path)) { *clear = true; return &plans[i]; }
    }
    return NULL;
}

static esp_err_t plan_change(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req, "403 Forbidden", "{\"error\":\"host\"}");
    if (!paired_request(req)) return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    bool clear = false;
    const remote_plan_t *plan = find_plan_action(req->uri, &clear);
    if (!plan) return reply(req, "404 Not Found", "{\"error\":\"unknown_plan\"}");
    if (req->content_len == 0 || req->content_len > USAGE_API_KEY_MAX)
        return reply(req, "400 Bad Request", "{\"error\":\"invalid_key\"}");
    char *body = calloc(1, USAGE_API_KEY_MAX + 1);
    if (!body) return reply(req, "503 Service Unavailable", "{\"error\":\"low_memory\"}");
    esp_err_t err = body_read(req, body, USAGE_API_KEY_MAX + 1);
    if (err != ESP_OK) {
        /* content_len was pre-checked, so body_read can only fail on its
           transport deadline: a delivery problem, not a key problem. Answer
           408 and close instead of blaming the key. */
        plan_monitor_secure_zero(body, USAGE_API_KEY_MAX + 1);
        free(body);
        return reply(req, "408 Request Timeout", "{\"error\":\"body_timeout\"}");
    }
    /* Same linearization as music commands: disabling remote during body
       reception must prevent this request from entering the plan worker. */
    xSemaphoreTake(lock, portMAX_DELAY);
    bool allowed = authorized(req);
    if (allowed) {
        err = clear ? (req->content_len == 5 && !memcmp(body, "clear", 5) ?
                      plan->clear_key() : ESP_ERR_INVALID_ARG) :
                      plan->set_key(body, req->content_len);
    }
    xSemaphoreGive(lock);
    plan_monitor_secure_zero(body, USAGE_API_KEY_MAX + 1);
    free(body);
    if (err != ESP_OK) {
        if (err == ESP_ERR_NO_MEM || err == ESP_ERR_INVALID_STATE)
            return reply(req, "503 Service Unavailable", "{\"error\":\"not_ready_or_low_memory\"}");
        return reply(req, "400 Bad Request", "{\"error\":\"invalid_key\"}");
    }
    if (!allowed) return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    return reply(req, "202 Accepted", "{\"accepted\":true}");
}

static esp_err_t start_server(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = REMOTE_PORT;
    cfg.ctrl_port = 32769; /* Provisioning uses the default 32768. */
    cfg.max_open_sockets = 3;
    cfg.max_uri_handlers = 6;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.stack_size = 6144;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 1;
    cfg.send_wait_timeout = 1;
    esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) { server = NULL; return err; }
    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = root},
        {.uri = "/api/pair", .method = HTTP_POST, .handler = pair},
        {.uri = "/api/status", .method = HTTP_GET, .handler = snapshot},
        {.uri = "/api/command", .method = HTTP_POST, .handler = command},
        {.uri = "/api/plans", .method = HTTP_GET, .handler = plan_list},
        {.uri = "/api/plans/*", .method = HTTP_POST, .handler = plan_change},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        err = httpd_register_uri_handler(server, &routes[i]);
        if (err != ESP_OK) { httpd_stop(server); server = NULL; return err; }
    }
    return ESP_OK;
}

/* Publish credentials only for a fully started, still-requested listener. */
static void server_ready(uint32_t session, esp_err_t err, const char *new_token, const char *pin)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (generation == session && status.enabled) {
        status.running = err == ESP_OK;
        status.error = err;
        if (err == ESP_OK) {
            memcpy(token, new_token, sizeof(token));
            memcpy(status.pin, pin, sizeof(status.pin));
            status.paired = false;
            bad_pins = 0;
            locked_until = 0;
        } else status.enabled = false;
    }
    xSemaphoreGive(lock);
}

static bool retire_if_idle(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    bool idle = !status.enabled && !server;
    if (idle) worker = NULL;
    xSemaphoreGive(lock);
    return idle;
}

static void remote_worker(void *arg)
{
    (void)arg;
    uint32_t active_generation = 0;
    for (;;) {
        xSemaphoreTake(lock, portMAX_DELAY);
        bool enabled = status.enabled;
        uint32_t session = generation;
        xSemaphoreGive(lock);
        if (server && (!enabled || session != active_generation)) {
            httpd_stop(server); /* No mutex: an in-flight handler may need it. */
            server = NULL;
            xSemaphoreTake(lock, portMAX_DELAY);
            status.running = false;
            xSemaphoreGive(lock);
        }
        if (enabled && !server) {
            uint8_t random[16];
            esp_fill_random(random, sizeof(random));
            char new_token[33], pin[7];
            for (int i = 0; i < 16; ++i) snprintf(new_token + i * 2, 3, "%02x", random[i]);
            snprintf(pin, sizeof(pin), "%06lu", (unsigned long)(esp_random() % 1000000));
            esp_err_t err = resource_guard_begin(RESOURCE_REMOTE);
            if (err == ESP_OK) {
                err = start_server();
                resource_guard_end();
            }
            active_generation = session;
            server_ready(session, err, new_token, pin);
            /* Recheck a switch change that raced startup, without sleeping. */
            continue;
        }
        if (retire_if_idle()) {
            resource_guard_log("remote worker retiring");
            vTaskDelete(NULL);
            return;
        }
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

esp_err_t remote_control_init(void)
{
    if (lock) return ESP_OK;
    esp_err_t err = resource_guard_init();
    if (err != ESP_OK) return err;
    lock = xSemaphoreCreateMutex();
    return lock ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t remote_control_enable(bool enabled)
{
    if (!lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (enabled != status.enabled) {
        ++generation;
        status.enabled = enabled;
        /* `running` describes the current session's listener only. Clear it here:
           the PIN and token are wiped below, but the previous httpd was still up
           until the worker stops it, and that window must not look authorized. */
        status.running = false;
        status.paired = false;
        status.error = ESP_OK;
        memset(token, 0, sizeof(token));
        memset(status.pin, 0, sizeof(status.pin));
    }
    esp_err_t err = ESP_OK;
    if (status.enabled && !worker) {
        if (xTaskCreate(remote_worker, "remote_ctl", 3072, NULL, 3, &worker) != pdPASS) {
            worker = NULL;
            status.enabled = false;
            status.error = err = ESP_ERR_NO_MEM;
        }
    }
    if (worker) xTaskNotifyGive(worker);
    xSemaphoreGive(lock);
    return err;
}

void remote_control_status(remote_status_t *out)
{
    if (!lock) { *out = (remote_status_t){.error = ESP_ERR_INVALID_STATE}; return; }
    xSemaphoreTake(lock, portMAX_DELAY);
    *out = status;
    xSemaphoreGive(lock);
    char host[48];
    if (interface_host("WIFI_STA_DEF", host, sizeof(host)) || interface_host("WIFI_AP_DEF", host, sizeof(host)))
        snprintf(out->address, sizeof(out->address), "http://%.39s", host);
}
