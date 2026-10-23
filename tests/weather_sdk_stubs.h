#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#define portMAX_DELAY 0
#define pdPASS 1
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define NVS_READONLY 0
#define NVS_READWRITE 1
#define WIFI_ST_CONNECTED 4
#define HTTP_EVENT_ON_DATA 1
typedef void *SemaphoreHandle_t;
typedef void *TimerHandle_t;
typedef int nvs_handle_t;
typedef struct {int state;} wifi_status_t;
typedef struct {int event_id,data_len;void *data,*user_data;} esp_http_client_event_t;
typedef struct {const char *url;int timeout_ms;void (*crt_bundle_attach)(void);bool disable_auto_redirect;int (*event_handler)(esp_http_client_event_t*);void *user_data;} esp_http_client_config_t;
typedef esp_http_client_config_t *esp_http_client_handle_t;
SemaphoreHandle_t xSemaphoreCreateMutex(void);
int xSemaphoreTake(SemaphoreHandle_t,int);
void xSemaphoreGive(SemaphoreHandle_t);
void vSemaphoreDelete(SemaphoreHandle_t);
int xTaskCreate(void (*)(void*),const char*,int,void*,int,void*);
void vTaskDelete(void*);
void vTaskDelay(int);
TimerHandle_t xTimerCreate(const char*,int,int,void*,void (*)(TimerHandle_t));
int xTimerStart(TimerHandle_t,int);
int xTimerDelete(TimerHandle_t,int);
void wifi_get_status(wifi_status_t*);
int64_t esp_timer_get_time(void);
void esp_crt_bundle_attach(void);
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t*);
void esp_http_client_set_header(esp_http_client_handle_t,const char*,const char*);
int esp_http_client_perform(esp_http_client_handle_t);
int esp_http_client_get_status_code(esp_http_client_handle_t);
void esp_http_client_cleanup(esp_http_client_handle_t);
int nvs_open(const char*,int,nvs_handle_t*);
int nvs_get_blob(int,const char*,void*,size_t*);
int nvs_set_blob(int,const char*,const void*,size_t);
int nvs_commit(int);
void nvs_close(int);
