#include "remote_control.h"
#include "remote_reminder.h"
#include "board.h"
#include "ai_control.h"
#include "weather.h"
#include "remote_protocol.h"
#include "remote_device.h"
#include "wifi.h"
#include <math.h>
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
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#define REMOTE_PORT 8080
static SemaphoreHandle_t lock;
static TaskHandle_t worker;
static remote_status_t status;
static uint32_t generation;
static char token[33];
static unsigned bad_pins;
static int64_t locked_until;
/* Volatile lease: never persisted, never renewed by unrelated HTTP traffic. */
static int64_t privacy_until;
static bool privacy_dark, privacy_uncertain;

/* Caller holds lock. Retry a failed restore on every worker tick. */
static esp_err_t privacy_update(void)
{
    bool dark = status.enabled && status.running && status.paired &&
                privacy_until > esp_timer_get_time();
    if (!dark) privacy_until = 0;
    if (dark == privacy_dark && !privacy_uncertain) return ESP_OK;
    esp_err_t err = board_lcd_backlight(!dark);
    privacy_uncertain = err != ESP_OK;
    if (err == ESP_OK) privacy_dark = dark;
    return err;
}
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

/* Only this authenticated endpoint may request or renew screen privacy. */
static esp_err_t privacy(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req, "403 Forbidden", "{\"error\":\"host\"}");
    xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = authorized(req);
    xSemaphoreGive(lock);
    if (!ok) return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    char body[16];
    if (body_read(req, body, sizeof(body)) != ESP_OK ||
        (strcmp(body, "on") && strcmp(body, "off") && strcmp(body, "heartbeat")) ||
        strlen(body) != req->content_len)
        return reply(req, "400 Bad Request", "{\"error\":\"invalid_body\"}");
    xSemaphoreTake(lock, portMAX_DELAY);
    if (!authorized(req)) {
        xSemaphoreGive(lock);
        return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    }
    int64_t now = esp_timer_get_time();
    if (!strcmp(body, "on") || (!strcmp(body, "heartbeat") && privacy_until > now))
        privacy_until = now + 15000000;
    else privacy_until = 0;
    esp_err_t err = privacy_update();
    bool dark = privacy_dark;
    if (err != ESP_OK) privacy_until = 0; /* Never black out later after a failed request. */
    xSemaphoreGive(lock);
    if (err != ESP_OK) return reply(req, "503 Service Unavailable", "{\"error\":\"backlight_failed\"}");
    return reply(req, "200 OK", dark ? "{\"privacy\":true}" : "{\"privacy\":false}");
}

static esp_err_t reminder(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req, "403 Forbidden", "{\"error\":\"host\"}");
    xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = authorized(req);
    xSemaphoreGive(lock);
    if (!ok) return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    char body[1024];
    remote_reminder_t item;
    esp_err_t err = body_read(req, body, sizeof(body));
    if (err != ESP_OK) return reply(req, err == ESP_ERR_TIMEOUT ? "408 Request Timeout" : "400 Bad Request", "{\"error\":\"invalid_body\"}");
    if (!remote_reminder_parse(body, req->content_len, &item))
        return reply(req, "400 Bad Request", "{\"error\":\"invalid_reminder\"}");
    xSemaphoreTake(lock, portMAX_DELAY);
    ok = authorized(req);
    reminder_result_t result = ok ? remote_reminder_submit(&item) : REMINDER_INVALID;
    xSemaphoreGive(lock);
    memset(body, 0, sizeof(body));
    memset(&item, 0, sizeof(item));
    if (!ok) return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    if (result == REMINDER_BUSY) return reply(req, "409 Conflict", "{\"error\":\"reminder_queue_full\"}");
    return reply(req, "202 Accepted", result == REMINDER_DUPLICATE ?
        "{\"accepted\":true,\"duplicate\":true}" : "{\"accepted\":true,\"duplicate\":false}");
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
    case REMOTE_CAMERA_ON: accepted = media_camera_remote(true) == ESP_OK; break;
    case REMOTE_CAMERA_OFF: accepted = media_camera_remote(false) == ESP_OK; break;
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

static esp_err_t ai_snapshot(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req,"403 Forbidden","{\"error\":\"host\"}");
    if (!paired_request(req)) return reply(req,"401 Unauthorized","{\"error\":\"pair_required\"}");
    ai_config_t *config=calloc(1,sizeof(*config));
    ai_status_t *state=calloc(1,sizeof(*state));
    if (!config || !state) {free(config);free(state);return reply(req,"503 Service Unavailable","{\"error\":\"low_memory\"}");}
    ai_control_snapshot(state,config);
    cJSON *json=cJSON_CreateObject();
    bool ok=json && cJSON_AddBoolToObject(json,"busy",state->busy) &&
        cJSON_AddBoolToObject(json,"has_key",state->has_key) && cJSON_AddBoolToObject(json,"has_asr_key",state->has_asr_key) &&
        cJSON_AddNumberToObject(json,"phase",state->phase) && cJSON_AddNumberToObject(json,"sequence",state->sequence) &&
        cJSON_AddNumberToObject(json,"error",state->error) && cJSON_AddNumberToObject(json,"http_status",state->http_status) &&
        cJSON_AddStringToObject(json,"transcript",state->transcript) && cJSON_AddStringToObject(json,"reply",state->reply) &&
        cJSON_AddStringToObject(json,"endpoint",config->endpoint) && cJSON_AddStringToObject(json,"model",config->model) &&
        cJSON_AddStringToObject(json,"asr_endpoint",config->asr_endpoint) && cJSON_AddStringToObject(json,"asr_model",config->asr_model);
    char *body=ok ? cJSON_PrintUnformatted(json) : NULL;cJSON_Delete(json);
    plan_monitor_secure_zero(config,sizeof(*config));free(config);free(state);
    if (!body) return reply(req,"503 Service Unavailable","{\"error\":\"low_memory\"}");
    esp_err_t err=paired_request(req) ? reply(req,"200 OK",body) : reply(req,"401 Unauthorized","{\"error\":\"pair_required\"}");
    plan_monitor_secure_zero(body,strlen(body));free(body);return err;
}
static bool ai_config_field(cJSON *json,const char *name,char *out,size_t size)
{
    cJSON *value=cJSON_GetObjectItemCaseSensitive(json,name);
    if (!cJSON_IsString(value) || strlen(value->valuestring)>=size) return false;
    strcpy(out,value->valuestring);return true;
}
static esp_err_t ai_command(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req,"403 Forbidden","{\"error\":\"host\"}");
    if (!paired_request(req)) return reply(req,"401 Unauthorized","{\"error\":\"pair_required\"}");
    char *body=calloc(1,3072);
    ai_config_t *config=calloc(1,sizeof(*config));
    if (!body || !config) {free(body);free(config);return reply(req,"503 Service Unavailable","{\"error\":\"low_memory\"}");}
    esp_err_t err=body_read(req,body,3072);
    cJSON *json=err==ESP_OK && strlen(body)==req->content_len && !strstr(body,"\\u0000") ? cJSON_ParseWithOpts(body,NULL,true) : NULL;
    cJSON *action=cJSON_GetObjectItemCaseSensitive(json,"action");
    cJSON *text=cJSON_GetObjectItemCaseSensitive(json,"text");
    bool valid=cJSON_IsObject(json) && cJSON_IsString(action);
    if (valid && !strcmp(action->valuestring,"configure")) {
        valid=ai_config_field(json,"endpoint",config->endpoint,sizeof(config->endpoint)) &&
            ai_config_field(json,"model",config->model,sizeof(config->model)) &&
            ai_config_field(json,"key",config->key,sizeof(config->key)) &&
            ai_config_field(json,"asr_endpoint",config->asr_endpoint,sizeof(config->asr_endpoint)) &&
            ai_config_field(json,"asr_model",config->asr_model,sizeof(config->asr_model)) &&
            ai_config_field(json,"asr_key",config->asr_key,sizeof(config->asr_key));
    }
    bool paired=false;
    if (valid) {
        xSemaphoreTake(lock,portMAX_DELAY);paired=authorized(req);
        err=ESP_ERR_INVALID_ARG;
        if (paired) {
            const char *a=action->valuestring;
            if (!strcmp(a,"configure")) err=ai_control_configure(config);
            else if (!strcmp(a,"record")) err=ai_control_submit(NULL);
            else if (!strcmp(a,"text") && cJSON_IsString(text)) err=ai_control_submit(text->valuestring);
            else if (!strcmp(a,"stop")) {ai_control_stop_recording();err=ESP_OK;}
            else if (!strcmp(a,"cancel")) {ai_control_cancel();err=ESP_OK;}
            else if (!strcmp(a,"clear") && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json,"confirm"))) err=ai_control_clear();
        }
        xSemaphoreGive(lock);
    } else err=ESP_ERR_INVALID_ARG;
    /* cJSON duplicates strings: wipe credentials in both copies. */
    for(cJSON *field=json ? json->child : NULL;field;field=field->next)
        if(cJSON_IsString(field)) plan_monitor_secure_zero(field->valuestring,strlen(field->valuestring));
    cJSON_Delete(json);plan_monitor_secure_zero(body,3072);free(body);
    plan_monitor_secure_zero(config,sizeof(*config));free(config);
    if (valid && !paired) return reply(req,"401 Unauthorized","{\"error\":\"pair_required\"}");
    if (err==ESP_ERR_INVALID_ARG || err==ESP_ERR_INVALID_SIZE) return reply(req,"400 Bad Request","{\"error\":\"invalid_ai_request\"}");
    if (err==ESP_ERR_INVALID_STATE) return reply(req,"409 Conflict","{\"error\":\"ai_busy_or_not_configured\"}");
    if (err!=ESP_OK) return reply(req,"503 Service Unavailable","{\"error\":\"ai_unavailable\"}");
    return reply(req,"202 Accepted","{\"accepted\":true}");
}

/* HTTP task owns upload state; worker cleans it only after httpd_stop joins. */
#define UPLOAD_LIMIT (128U * 1024U * 1024U)
#define UPLOAD_CHUNK (32U * 1024U)
static struct {
    char path[128], temporary[160], id[17];
    size_t total, received;
    int64_t touched;
} upload;

static void upload_clear(void)
{
    if (upload.temporary[0]) remove(upload.temporary);
    memset(&upload, 0, sizeof(upload));
}

static esp_err_t camera_preview(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req, "403 Forbidden", "{\"error\":\"host\"}");
    xSemaphoreTake(lock, portMAX_DELAY);
    bool paired = authorized(req);
    bool active = paired && media_camera_remote_refresh();
    xSemaphoreGive(lock);
    if (!paired) return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    if (!active) return reply(req, "410 Gone", "{\"error\":\"camera_inactive\"}");
    camera_still_t still = {0};
    if (camera_capture_still(&still, 0) != ESP_OK)
        return reply(req, "409 Conflict", "{\"error\":\"camera_not_ready\"}");
    if (still.is_jpeg || still.width != CAMERA_FRAME_W || still.height != CAMERA_FRAME_H ||
        still.len != CAMERA_FRAME_W * CAMERA_FRAME_H * 2) {
        camera_still_free(&still);
        return reply(req, "503 Service Unavailable", "{\"error\":\"frame_format\"}");
    }
    if (!paired_request(req)) {
        camera_still_free(&still);
        return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    }
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    esp_err_t err = httpd_resp_send(req, (const char *)still.data, still.len);
    camera_still_free(&still);
    return err;
}

static esp_err_t upload_start(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req, "403 Forbidden", "{\"error\":\"host\"}");
    if (!paired_request(req)) return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    if (!media_sd_ready()) return reply(req, "409 Conflict", "{\"error\":\"sd_not_ready\"}");
    char body[512];
    if (body_read(req, body, sizeof(body)) != ESP_OK)
        return reply(req, "400 Bad Request", "{\"error\":\"invalid_body\"}");
    cJSON *json = cJSON_Parse(body);
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(json, "name");
    const cJSON *size = cJSON_GetObjectItemCaseSensitive(json, "size");
    const char *dir = cJSON_IsString(name) ? remote_upload_directory(name->valuestring) : NULL;
    bool valid = dir && cJSON_IsNumber(size) && size->valuedouble >= 1 &&
        size->valuedouble <= UPLOAD_LIMIT && size->valuedouble == (size_t)size->valuedouble;
    if (!valid) {
        cJSON_Delete(json);
        return reply(req, "400 Bad Request", "{\"error\":\"unsupported_name_format_or_size\"}");
    }
    if (upload.id[0] && esp_timer_get_time() - upload.touched < 60000000) {
        cJSON_Delete(json);
        return reply(req, "409 Conflict", "{\"error\":\"upload_busy\"}");
    }
    upload_clear();
    char path[128];
    snprintf(path, sizeof(path), "%s/%s", dir, name->valuestring);
    struct stat st;
    if (stat(path, &st) == 0) {
        cJSON_Delete(json);
        return reply(req, "409 Conflict", "{\"error\":\"file_exists\"}");
    }
    if (mkdir(dir, 0775) != 0 && errno != EEXIST) {
        cJSON_Delete(json);
        return reply(req, "507 Insufficient Storage", "{\"error\":\"sd_write_failed\"}");
    }
    if (!paired_request(req)) {
        cJSON_Delete(json);
        return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    }
    strcpy(upload.path, path);
    upload.total = (size_t)size->valuedouble;
    cJSON_Delete(json);
    snprintf(upload.id, sizeof(upload.id), "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
    snprintf(upload.temporary, sizeof(upload.temporary), "%s/.upload-%s.part", dir, upload.id);
    FILE *fp = fopen(upload.temporary, "wx");
    if (!fp) {
        /* Never remove an existing file if exclusive creation failed. */
        memset(&upload, 0, sizeof(upload));
        return reply(req, "507 Insufficient Storage", "{\"error\":\"sd_write_failed\"}");
    }
    if (fclose(fp) != 0) {
        upload_clear();
        return reply(req, "507 Insufficient Storage", "{\"error\":\"sd_write_failed\"}");
    }
    upload.touched = esp_timer_get_time();
    char result[80];
    snprintf(result, sizeof(result), "{\"id\":\"%s\",\"chunk_size\":%u}", upload.id, UPLOAD_CHUNK);
    return reply(req, "200 OK", result);
}

static esp_err_t upload_chunk(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req, "403 Forbidden", "{\"error\":\"host\"}");
    if (!paired_request(req)) return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    char id[24], offset[24], expected[24];
    snprintf(expected, sizeof(expected), "%zu", upload.received);
    if (!upload.id[0] || httpd_req_get_hdr_value_str(req, "X-Upload-Id", id, sizeof(id)) != ESP_OK ||
        strcmp(id, upload.id)) return reply(req, "409 Conflict", "{\"error\":\"upload_not_found\"}");
    if (esp_timer_get_time() - upload.touched >= 60000000) {
        upload_clear();
        return reply(req, "408 Request Timeout", "{\"error\":\"upload_expired\"}");
    }
    if (httpd_req_get_hdr_value_str(req, "X-Upload-Offset", offset, sizeof(offset)) != ESP_OK ||
        strcmp(offset, expected) || !req->content_len || req->content_len > UPLOAD_CHUNK ||
        req->content_len > upload.total - upload.received)
        return reply(req, "400 Bad Request", "{\"error\":\"invalid_chunk\"}");
    struct stat current;
    bool intact = stat(upload.temporary, &current) == 0 && (size_t)current.st_size == upload.received;
    char *buffer = malloc(4096);
    FILE *fp = buffer && intact && media_sd_ready() ? fopen(upload.temporary, "ab") : NULL;
    const char *error = "sd_write_failed";
    bool ok = fp != NULL;
    size_t got = 0;
    int64_t deadline = esp_timer_get_time() + 5000000;
    while (ok && got < req->content_len) {
        if (!paired_request(req) || esp_timer_get_time() > deadline) { ok = false; error = "upload_interrupted"; break; }
        size_t want = req->content_len - got;
        if (want > 4096) want = 4096;
        int n = httpd_req_recv(req, buffer, want);
        if (n <= 0) { ok = false; error = "upload_interrupted"; break; }
        if (fwrite(buffer, 1, (size_t)n, fp) != (size_t)n) { ok = false; break; }
        got += (size_t)n;
    }
    free(buffer);
    if (fp) {
        if (fflush(fp) != 0 || fsync(fileno(fp)) != 0) ok = false;
        if (fclose(fp) != 0) ok = false;
    }
    if (!ok) {
        upload_clear();
        char body[80]; snprintf(body, sizeof(body), "{\"error\":\"%s\"}", error);
        return reply(req, "503 Service Unavailable", body);
    }
    upload.received += got;
    upload.touched = esp_timer_get_time();
    bool done = upload.received == upload.total;
    bool queued = false;
    /* Serialize the final mutation with remote disable/session rotation. */
    xSemaphoreTake(lock, portMAX_DELAY);
    bool allowed = authorized(req);
    if (allowed && done) {
        struct stat st;
        ok = stat(upload.path, &st) != 0 && rename(upload.temporary, upload.path) == 0;
        if (ok) {
            upload.temporary[0] = 0;
            queued = media_import_file(upload.path);
        }
    }
    xSemaphoreGive(lock);
    if (!allowed || !ok) {
        upload_clear();
        return reply(req, allowed ? "507 Insufficient Storage" : "401 Unauthorized",
                     allowed ? "{\"error\":\"commit_failed\"}" : "{\"error\":\"pair_required\"}");
    }
    char body[128];
    snprintf(body, sizeof(body), "{\"received\":%zu,\"done\":%s,\"catalog_queued\":%s}",
             upload.received, done ? "true" : "false", queued ? "true" : "false");
    if (done) upload_clear();
    return reply(req, "200 OK", body);
}

static esp_err_t upload_cancel(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req, "403 Forbidden", "{\"error\":\"host\"}");
    if (!paired_request(req)) return reply(req, "401 Unauthorized", "{\"error\":\"pair_required\"}");
    char id[24];
    if (httpd_req_get_hdr_value_str(req, "X-Upload-Id", id, sizeof(id)) == ESP_OK && !strcmp(id, upload.id))
        upload_clear();
    return reply(req, "200 OK", "{\"cancelled\":true}");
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

static esp_err_t weather_get(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req,"403 Forbidden","{\"error\":\"host\"}");
    if (!paired_request(req)) return reply(req,"401 Unauthorized","{\"error\":\"pair_required\"}");
    weather_status_t s; weather_snapshot(&s);
    cJSON *root=cJSON_CreateObject(); bool ok=root!=NULL;
#define STR(obj,key,value) do { if(ok) ok=cJSON_AddStringToObject(obj,key,value)!=NULL; } while(0)
#define NUM(key,value) do { if(ok) ok=cJSON_AddNumberToObject(root,key,value)!=NULL; } while(0)
#define BOOL(key,value) do { if(ok) ok=cJSON_AddBoolToObject(root,key,value)!=NULL; } while(0)
    BOOL("configured",s.configured); BOOL("busy",s.busy); BOOL("has_data",s.has_data); BOOL("stale",s.stale);
    NUM("error",s.error); NUM("api_code",s.api_code); NUM("http_status",s.http_status);
    NUM("sequence",s.sequence); NUM("age_seconds",s.age_seconds); STR(root,"adcode",s.adcode);
    STR(root,"city",s.data.city); STR(root,"province",s.data.province); STR(root,"reporttime",s.data.reporttime);
    STR(root,"forecast_time",s.data.forecast_time); STR(root,"weather",s.data.weather);
    STR(root,"temperature",s.data.temperature); STR(root,"humidity",s.data.humidity);
    STR(root,"winddirection",s.data.winddirection); STR(root,"windpower",s.data.windpower);
    cJSON *days=ok?cJSON_AddArrayToObject(root,"days"):NULL; ok=ok && days;
    for (int i=0;ok && i<s.data.day_count;++i) {
        const weather_day_t *d=&s.data.days[i]; cJSON *item=cJSON_CreateObject();
        if (!item || !cJSON_AddItemToArray(days,item)) { cJSON_Delete(item);ok=false;break; }
        STR(item,"date",d->date); STR(item,"week",d->week);
        STR(item,"dayweather",d->dayweather); STR(item,"nightweather",d->nightweather);
        STR(item,"daytemp",d->daytemp); STR(item,"nighttemp",d->nighttemp);
        STR(item,"daywind",d->daywind); STR(item,"nightwind",d->nightwind);
        STR(item,"daypower",d->daypower); STR(item,"nightpower",d->nightpower);
    }
#undef STR
#undef NUM
#undef BOOL
    char *body=ok?cJSON_PrintUnformatted(root):NULL; cJSON_Delete(root);
    if (!body) return reply(req,"503 Service Unavailable","{\"error\":\"low_memory\"}");
    esp_err_t err=paired_request(req)?reply(req,"200 OK",body):reply(req,"401 Unauthorized","{\"error\":\"pair_required\"}");
    free(body); return err;
}
static esp_err_t weather_post(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req,"403 Forbidden","{\"error\":\"host\"}");
    if (!paired_request(req)) return reply(req,"401 Unauthorized","{\"error\":\"pair_required\"}");
    char body[256]; esp_err_t read=body_read(req,body,sizeof(body));
    if (read!=ESP_OK) {
        plan_monitor_secure_zero(body,sizeof(body));
        return reply(req,"400 Bad Request","{\"error\":\"invalid_body\"}");
    }
    cJSON *json=strlen(body)==req->content_len && !strstr(body,"\\u0000")?cJSON_ParseWithOpts(body,NULL,true):NULL;
    cJSON *action=cJSON_GetObjectItemCaseSensitive(json,"action");
    cJSON *key=cJSON_GetObjectItemCaseSensitive(json,"key");
    cJSON *city=cJSON_GetObjectItemCaseSensitive(json,"adcode");
    esp_err_t err=ESP_ERR_INVALID_ARG;
    xSemaphoreTake(lock,portMAX_DELAY); bool paired=authorized(req);
    if (paired && cJSON_IsString(action)) {
        if (!strcmp(action->valuestring,"configure") && cJSON_IsString(key) && cJSON_IsString(city))
            err=weather_configure(key->valuestring,city->valuestring);
        else if (!strcmp(action->valuestring,"refresh")) err=weather_refresh();
        else if (!strcmp(action->valuestring,"clear") && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json,"confirm"))) err=weather_clear();
    }
    xSemaphoreGive(lock);
    if (cJSON_IsString(key)) plan_monitor_secure_zero(key->valuestring,strlen(key->valuestring));
    cJSON_Delete(json); plan_monitor_secure_zero(body,sizeof(body));
    if (!paired) return reply(req,"401 Unauthorized","{\"error\":\"pair_required\"}");
    if (err==ESP_ERR_TIMEOUT) return reply(req,"429 Too Many Requests","{\"error\":\"weather_cooldown\"}");
    if (err==ESP_ERR_INVALID_ARG) return reply(req,"400 Bad Request","{\"error\":\"invalid_weather_config\"}");
    if (err!=ESP_OK) return reply(req,"409 Conflict","{\"error\":\"weather_unavailable\"}");
    return reply(req,"202 Accepted","{\"accepted\":true}");
}

static esp_err_t device_snapshot(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req,"403 Forbidden","{\"error\":\"host\"}");
    if (!paired_request(req)) return reply(req,"401 Unauthorized","{\"error\":\"pair_required\"}");
    remote_device_state_t state;remote_device_snapshot(&state);
    wifi_status_t wifi;wifi_get_status(&wifi);
    uint32_t wifi_seq=0,scan_seq=0;wifi_command_t wifi_command=WIFI_CMD_SCAN;
    esp_err_t wifi_error=ESP_OK,scan_error=ESP_OK;bool scanning=false;
    wifi_request_status(&wifi_seq,&wifi_command,&wifi_error);
    wifi_scan_status(&scan_seq,&scanning,&scan_error);
    cJSON *json=cJSON_CreateObject();bool ok=json!=NULL;
#define NUM(key,value) do { if(ok) ok=cJSON_AddNumberToObject(json,key,value)!=NULL; } while(0)
#define BOOL(key,value) do { if(ok) ok=cJSON_AddBoolToObject(json,key,value)!=NULL; } while(0)
#define STR(key,value) do { if(ok) ok=cJSON_AddStringToObject(json,key,value)!=NULL; } while(0)
    BOOL("ready",state.ready);BOOL("busy",state.busy);NUM("sequence",state.sequence);NUM("error",state.error);
    NUM("page",state.page);NUM("modules",state.modules);NUM("active_modules",state.active_modules);
    BOOL("auto_rotate",state.auto_rotate);BOOL("accent_cyan",state.accent_cyan);BOOL("gallery_zoom",state.gallery_zoom);
    NUM("camera_flags",state.camera_flags);NUM("view_index",state.view_index);NUM("view_count",state.view_count);
    NUM("view_frame",state.view_frame);NUM("view_progress",state.view_progress);
    BOOL("video_playing",state.video_playing);BOOL("video_paused",state.video_paused);
    STR("view_name",state.view_name);STR("view_detail",state.view_detail);STR("delete_target",state.delete_target);
    NUM("wifi_state",wifi.state);STR("wifi_ssid",wifi.ssid);NUM("wifi_rssi",wifi.rssi);NUM("wifi_error",wifi.error);
    NUM("wifi_sequence",wifi_seq);NUM("wifi_command",wifi_command);NUM("wifi_command_error",wifi_error);
    BOOL("wifi_scanning",scanning);NUM("scan_sequence",scan_seq);NUM("scan_error",scan_error);
    plan_monitor_info_t plan;plan_monitor_info(&plan);
    BOOL("usage_available",plan.has_snapshot);BOOL("usage_busy",plan.busy);NUM("usage_result",plan.result);
    NUM("rolling",plan.snapshot.rolling.status==USAGE_WIN_UNKNOWN ? -1 : plan.snapshot.rolling.percent);
    NUM("weekly",plan.snapshot.weekly.status==USAGE_WIN_UNKNOWN ? -1 : plan.snapshot.weekly.percent);
    NUM("monthly",plan.snapshot.monthly.status==USAGE_WIN_UNKNOWN ? -1 : plan.snapshot.monthly.percent);
#undef NUM
#undef BOOL
#undef STR
    cJSON *list=ok ? cJSON_AddArrayToObject(json,"networks") : NULL;
    ok=ok && list;
    wifi_ap_t aps[24];int count=wifi_scan_results(aps,24);
    for (int i=0;ok && i<count;++i) {
        cJSON *item=cJSON_CreateObject();
        if (!item) {ok=false;break;}
        if (!cJSON_AddItemToArray(list,item)) {cJSON_Delete(item);ok=false;break;}
        ok=cJSON_AddStringToObject(item,"ssid",aps[i].ssid) &&
           cJSON_AddNumberToObject(item,"rssi",aps[i].rssi) && cJSON_AddBoolToObject(item,"secure",aps[i].secure);
    }
    char *body=ok ? cJSON_PrintUnformatted(json) : NULL;cJSON_Delete(json);
    if (!body) return reply(req,"503 Service Unavailable","{\"error\":\"low_memory\"}");
    esp_err_t result=paired_request(req) ? reply(req,"200 OK",body) : reply(req,"401 Unauthorized","{\"error\":\"pair_required\"}");
    free(body);return result;
}

static esp_err_t device_command(httpd_req_t *req)
{
    if (!host_allowed(req)) return reply(req,"403 Forbidden","{\"error\":\"host\"}");
    if (!paired_request(req)) return reply(req,"401 Unauthorized","{\"error\":\"pair_required\"}");
    char body[1024];
    esp_err_t read=body_read(req,body,sizeof(body));
    if (read!=ESP_OK) {
        plan_monitor_secure_zero(body,sizeof(body));
        return reply(req,read==ESP_ERR_TIMEOUT ? "408 Request Timeout" : "400 Bad Request","{\"error\":\"invalid_body\"}");
    }
    /* Reject embedded NUL and trailing JSON before interpreting credentials. */
    const char *end=NULL;
    cJSON *json=strlen(body)==req->content_len && !strstr(body,"\\u0000") ? cJSON_ParseWithOpts(body,&end,true) : NULL;
    cJSON *action=cJSON_GetObjectItemCaseSensitive(json,"action");
    cJSON *value=cJSON_GetObjectItemCaseSensitive(json,"value");
    bool valid=cJSON_IsObject(json) && cJSON_IsString(action) &&
        (!value || (cJSON_IsNumber(value) && isfinite(value->valuedouble) &&
                    value->valuedouble>=0 && value->valuedouble<=63 && value->valuedouble==(int)value->valuedouble));
    remote_device_request_t command={0};
    command.value=value && cJSON_IsNumber(value) ? value->valueint : 0;
    command.action=valid ? remote_device_parse(action->valuestring,command.value) : DEVICE_NONE;
    valid=valid && command.action!=DEVICE_NONE;
    bool disruptive=command.action==DEVICE_RESTART || command.action==DEVICE_WIFI_CONNECT ||
        command.action==DEVICE_WIFI_OFF || command.action==DEVICE_WIFI_FORGET ||
        command.action==DEVICE_REMOTE_OFF || command.action==DEVICE_GALLERY_DELETE || command.action==DEVICE_MODULE_MASK;
    if (disruptive && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json,"confirm"))) valid=false;
    if (command.action==DEVICE_WIFI_CONNECT) {
        cJSON *ssid=cJSON_GetObjectItemCaseSensitive(json,"ssid"),*pass=cJSON_GetObjectItemCaseSensitive(json,"password");
        if (!cJSON_IsString(ssid) || !cJSON_IsString(pass) || !ssid->valuestring[0] ||
            strlen(ssid->valuestring)>=sizeof(command.ssid) || strlen(pass->valuestring)>=sizeof(command.password)) valid=false;
        else {strcpy(command.ssid,ssid->valuestring);strcpy(command.password,pass->valuestring);}
        if (cJSON_IsString(pass)) plan_monitor_secure_zero(pass->valuestring,strlen(pass->valuestring));
    }
    if (command.action==DEVICE_GALLERY_DELETE) {
        cJSON *target=cJSON_GetObjectItemCaseSensitive(json,"target");
        if (!cJSON_IsString(target) || !target->valuestring[0] || strlen(target->valuestring)>=sizeof(command.target)) valid=false;
        else strcpy(command.target,target->valuestring);
    }
    cJSON_Delete(json);plan_monitor_secure_zero(body,sizeof(body));
    if (!valid) {plan_monitor_secure_zero(&command,sizeof(command));return reply(req,"400 Bad Request","{\"error\":\"invalid_device_command\"}");}
    uint32_t sequence=0;
    xSemaphoreTake(lock,portMAX_DELAY);
    bool paired=authorized(req),accepted=paired && remote_device_submit(&command,&sequence);
    xSemaphoreGive(lock);plan_monitor_secure_zero(&command,sizeof(command));
    if (!paired) return reply(req,"401 Unauthorized","{\"error\":\"pair_required\"}");
    if (!accepted) return reply(req,"409 Conflict","{\"error\":\"device_busy\"}");
    char response[64];snprintf(response,sizeof(response),"{\"accepted\":true,\"sequence\":%lu}",(unsigned long)sequence);
    return reply(req,"202 Accepted",response);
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
    cfg.max_uri_handlers = 18;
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
        {.uri = "/api/reminder", .method = HTTP_POST, .handler = reminder},
        {.uri = "/api/weather", .method = HTTP_GET, .handler = weather_get},
        {.uri = "/api/weather", .method = HTTP_POST, .handler = weather_post},
        {.uri = "/api/ai", .method = HTTP_GET, .handler = ai_snapshot},
        {.uri = "/api/ai", .method = HTTP_POST, .handler = ai_command},
        {.uri = "/api/privacy", .method = HTTP_POST, .handler = privacy},
        {.uri = "/api/status", .method = HTTP_GET, .handler = snapshot},
        {.uri = "/api/device", .method = HTTP_GET, .handler = device_snapshot},
        {.uri = "/api/device", .method = HTTP_POST, .handler = device_command},
        {.uri = "/api/command", .method = HTTP_POST, .handler = command},
        {.uri = "/api/camera/frame", .method = HTTP_GET, .handler = camera_preview},
        {.uri = "/api/upload/start", .method = HTTP_POST, .handler = upload_start},
        {.uri = "/api/upload/chunk", .method = HTTP_POST, .handler = upload_chunk},
        {.uri = "/api/upload/cancel", .method = HTTP_POST, .handler = upload_cancel},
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
    bool idle = !status.enabled && !server && !privacy_dark && !privacy_uncertain;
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
        (void)privacy_update();
        bool enabled = status.enabled;
        uint32_t session = generation;
        xSemaphoreGive(lock);
        if (server && (!enabled || session != active_generation)) {
            httpd_stop(server); /* No mutex: an in-flight handler may need it. */
            upload_clear();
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
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(250));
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
        privacy_until = 0;
        (void)privacy_update();
        (void)media_camera_remote(false);
        remote_device_cancel();
        remote_reminder_clear();
        ai_control_cancel();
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
