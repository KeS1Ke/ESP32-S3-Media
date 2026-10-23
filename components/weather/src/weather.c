#include "weather.h"
#include "weather_parse.h"
#include "wifi.h"
#include "nvs.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REFRESH_US (30LL*60*1000000)
#define COOLDOWN_US (60LL*1000000)
#define RESPONSE_CAP 16384
typedef struct { char key[33],city[7]; } config_t;
static SemaphoreHandle_t mutex;
static TimerHandle_t timer;
static config_t config;
static weather_status_t state;
static uint32_t generation;
static int64_t next_fetch, last_attempt, fetched;
static bool attempted;
static void wipe(void *p,size_t n) { volatile unsigned char *s=p; while(n--) *s++=0; }

typedef struct { char *body; size_t used; bool overflow; int64_t deadline; } response_t;
static esp_err_t receive(esp_http_client_event_t *event)
{
    response_t *r=event->user_data;
    if (!r || esp_timer_get_time()>r->deadline) return ESP_ERR_TIMEOUT;
    if (event->event_id==HTTP_EVENT_ON_DATA && event->data_len>0) {
        if ((size_t)event->data_len>RESPONSE_CAP-r->used) { r->overflow=true; return ESP_ERR_NO_MEM; }
        memcpy(r->body+r->used,event->data,event->data_len); r->used+=event->data_len;
    }
    return ESP_OK;
}
static esp_err_t fetch(const config_t *cfg,bool forecast,weather_data_t *data,int *api,int *http)
{
    char url[192];
    snprintf(url,sizeof(url),"https://restapi.amap.com/v3/weather/weatherInfo?key=%s&city=%s&extensions=%s&output=JSON",
             cfg->key,cfg->city,forecast?"all":"base");
    response_t r={.body=calloc(1,RESPONSE_CAP+1),.deadline=esp_timer_get_time()+20000000};
    if (!r.body) { wipe(url,sizeof(url)); return ESP_ERR_NO_MEM; }
    esp_http_client_config_t options={.url=url,.timeout_ms=10000,.crt_bundle_attach=esp_crt_bundle_attach,
        .disable_auto_redirect=true,.event_handler=receive,.user_data=&r};
    esp_http_client_handle_t client=esp_http_client_init(&options);
    esp_err_t err=ESP_ERR_NO_MEM;
    if (client) {
        esp_http_client_set_header(client,"Accept","application/json");
        esp_http_client_set_header(client,"Accept-Encoding","identity");
        err=esp_http_client_perform(client);
        *http=esp_http_client_get_status_code(client);
        if (err==ESP_OK && (*http!=200 || r.overflow || !weather_parse(r.body,r.used,cfg->city,forecast,data,api))) err=ESP_FAIL;
        esp_http_client_cleanup(client);
    }
    wipe(url,sizeof(url)); free(r.body); return err;
}
static void worker(void *unused)
{
    (void)unused;
    config_t cfg; uint32_t revision;
    xSemaphoreTake(mutex,portMAX_DELAY); cfg=config; revision=generation; xSemaphoreGive(mutex);
    weather_data_t *data=calloc(1,sizeof(*data));
    int api=0,http=0;
    esp_err_t err=!data?ESP_ERR_NO_MEM:!weather_valid_key(cfg.key)?ESP_ERR_INVALID_STATE:fetch(&cfg,false,data,&api,&http);
    /* Keep the two API calls in separate QPS windows. Only this worker waits. */
    if (err==ESP_OK) vTaskDelay(pdMS_TO_TICKS(1100));
    xSemaphoreTake(mutex,portMAX_DELAY); bool current=revision==generation; xSemaphoreGive(mutex);
    if (err==ESP_OK && current) err=fetch(&cfg,true,data,&api,&http);
    wipe(&cfg,sizeof(cfg));
    xSemaphoreTake(mutex,portMAX_DELAY);
    if (revision==generation) {
        state.error=err; state.api_code=api; state.http_status=http;
        if (err==ESP_OK) { state.data=*data; state.has_data=true; fetched=esp_timer_get_time(); }
    }
    state.busy=false; ++state.sequence;
    xSemaphoreGive(mutex);
    free(data); vTaskDelete(NULL);
}
/* Caller holds mutex. No worker stack is reserved while idle. */
static esp_err_t start(void)
{
    if (!state.configured || state.busy) return ESP_ERR_INVALID_STATE;
    wifi_status_t wifi; wifi_get_status(&wifi);
    if (wifi.state!=WIFI_ST_CONNECTED) { state.error=ESP_ERR_INVALID_STATE; return ESP_ERR_INVALID_STATE; }
    int64_t now=esp_timer_get_time();
    if (attempted && now-last_attempt<COOLDOWN_US) return ESP_ERR_TIMEOUT;
    state.busy=true;
    if (xTaskCreate(worker,"weather",12288,NULL,3,NULL)!=pdPASS) {
        state.busy=false; state.error=ESP_ERR_NO_MEM; next_fetch=now+COOLDOWN_US; return ESP_ERR_NO_MEM;
    }
    attempted=true; last_attempt=now; next_fetch=now+REFRESH_US; ++state.sequence;
    return ESP_OK;
}
static void tick(TimerHandle_t unused)
{
    (void)unused;
    if (xSemaphoreTake(mutex,0)!=pdTRUE) return;
    if (esp_timer_get_time()>=next_fetch) (void)start();
    xSemaphoreGive(mutex);
}
esp_err_t weather_init(void)
{
    if (mutex) return ESP_OK;
    mutex=xSemaphoreCreateMutex(); if (!mutex) return ESP_ERR_NO_MEM;
    nvs_handle_t nvs; size_t size=sizeof(config);
    if (nvs_open("box3_weather",NVS_READONLY,&nvs)==ESP_OK) {
        esp_err_t err=nvs_get_blob(nvs,"config_v1",&config,&size); nvs_close(nvs);
        if (err!=ESP_OK || size!=sizeof(config) || config.key[32] || config.city[6] ||
            !weather_valid_key(config.key) || !weather_valid_city(config.city)) wipe(&config,sizeof(config));
    }
    state.configured=config.key[0]!=0; strcpy(state.adcode,config.city);
    timer=xTimerCreate("weather_tick",pdMS_TO_TICKS(60000),pdTRUE,NULL,tick);
    if (!timer || xTimerStart(timer,0)!=pdPASS) {
        if (timer) xTimerDelete(timer,0);
        timer=NULL; vSemaphoreDelete(mutex); mutex=NULL; wipe(&config,sizeof(config)); return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
static esp_err_t save(const config_t *next)
{
    nvs_handle_t nvs; esp_err_t err=nvs_open("box3_weather",NVS_READWRITE,&nvs);
    if (err!=ESP_OK) return err;
    err=nvs_set_blob(nvs,"config_v1",next,sizeof(*next));
    if (err==ESP_OK) err=nvs_commit(nvs);
    nvs_close(nvs);
    if (err==ESP_OK) {
        config=*next; ++generation;
        bool busy=state.busy; uint32_t seq=state.sequence+1;
        memset(&state,0,sizeof(state)); state.busy=busy; state.sequence=seq;
        state.configured=config.key[0]!=0; strcpy(state.adcode,config.city); next_fetch=0;
    }
    return err;
}
esp_err_t weather_configure(const char *key,const char *city)
{
    if (!mutex) return ESP_ERR_INVALID_STATE;
    if (!key || (*key && !weather_valid_key(key)) || !weather_valid_city(city)) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(mutex,portMAX_DELAY);
    config_t next=config; if (*key) strcpy(next.key,key); strcpy(next.city,city);
    esp_err_t err=weather_valid_key(next.key)?save(&next):ESP_ERR_INVALID_ARG;
    wipe(&next,sizeof(next));
    if (err==ESP_OK) (void)start();
    xSemaphoreGive(mutex); return err;
}
esp_err_t weather_clear(void)
{
    if (!mutex) return ESP_ERR_INVALID_STATE;
    config_t empty={0}; xSemaphoreTake(mutex,portMAX_DELAY);
    esp_err_t err=save(&empty); xSemaphoreGive(mutex); return err;
}
esp_err_t weather_refresh(void)
{
    if (!mutex) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(mutex,portMAX_DELAY); esp_err_t err=start(); xSemaphoreGive(mutex); return err;
}
void weather_snapshot(weather_status_t *out)
{
    if (!out) return;
    memset(out,0,sizeof(*out)); if (!mutex) return;
    xSemaphoreTake(mutex,portMAX_DELAY); *out=state;
    if (out->has_data) out->age_seconds=(esp_timer_get_time()-fetched)/1000000;
    out->stale=out->has_data && (out->error!=ESP_OK || out->age_seconds>=1800);
    xSemaphoreGive(mutex);
}
