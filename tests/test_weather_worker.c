#include "weather_sdk_stubs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../components/weather/src/weather.c"
static int held,online=4,http_calls,http_error,clear_during_fetch,storage_error,create_error;
static int64_t now=1000000;
static void (*job)(void*);
static esp_http_client_config_t options;
static config_t disk;
SemaphoreHandle_t xSemaphoreCreateMutex(void){return (void*)1;}
int xSemaphoreTake(SemaphoreHandle_t m,int timeout){(void)m;(void)timeout;assert(!held);held=1;return 1;}
void xSemaphoreGive(SemaphoreHandle_t m){(void)m;assert(held);held=0;}
void vSemaphoreDelete(SemaphoreHandle_t m){(void)m;}
int xTaskCreate(void (*f)(void*),const char*n,int size,void*a,int p,void*h){(void)n;(void)size;(void)a;(void)p;(void)h;assert(held);if(create_error)return 0;assert(!job);job=f;return 1;}
void vTaskDelay(int ms){assert(!held&&ms==1100);now+=(int64_t)ms*1000;}
void vTaskDelete(void*a){(void)a;assert(!held);}
TimerHandle_t xTimerCreate(const char*n,int period,int repeat,void*a,void(*f)(TimerHandle_t)){(void)n;(void)a;assert(period==60000&&repeat&&f);return (void*)1;}
int xTimerStart(TimerHandle_t t,int wait){(void)t;(void)wait;return 1;}
int xTimerDelete(TimerHandle_t t,int wait){(void)t;(void)wait;return 1;}
void wifi_get_status(wifi_status_t*s){s->state=online;}
int64_t esp_timer_get_time(void){return now;}
void esp_crt_bundle_attach(void){}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t*c){assert(c->disable_auto_redirect&&c->crt_bundle_attach);options=*c;return &options;}
void esp_http_client_set_header(esp_http_client_handle_t c,const char*k,const char*v){(void)c;(void)k;(void)v;}
int esp_http_client_perform(esp_http_client_handle_t c){
 ++http_calls;assert(!held);assert(strstr(c->url,"https://restapi.amap.com/v3/weather/weatherInfo?key="));
 if(clear_during_fetch){clear_during_fetch=0;assert(weather_clear()==0);}
 if(http_error)return -1;
 const char *body=strstr(c->url,"extensions=all")?
 "{\"status\":\"1\",\"infocode\":\"10000\",\"forecasts\":[{\"adcode\":\"110101\",\"reporttime\":\"2026-10-23 08:00:00\",\"casts\":[{\"date\":\"2026-10-23\",\"week\":\"5\",\"dayweather\":\"晴\",\"nightweather\":\"晴\",\"daytemp\":\"12\",\"nighttemp\":\"2\",\"daywind\":\"北\",\"nightwind\":\"北\",\"daypower\":\"3\",\"nightpower\":\"3\"}]}]}":
 "{\"status\":\"1\",\"infocode\":\"10000\",\"lives\":[{\"province\":\"北京\",\"city\":\"东城区\",\"adcode\":\"110101\",\"weather\":\"晴\",\"temperature\":\"2\",\"winddirection\":\"北\",\"windpower\":\"3\",\"humidity\":\"45\",\"reporttime\":\"2026-10-23 10:00:00\"}]}";
 esp_http_client_event_t e={.event_id=HTTP_EVENT_ON_DATA,.data_len=strlen(body),.data=(void*)body,.user_data=c->user_data};return c->event_handler(&e);
}
int esp_http_client_get_status_code(esp_http_client_handle_t c){(void)c;return 200;}
void esp_http_client_cleanup(esp_http_client_handle_t c){(void)c;}
int nvs_open(const char*n,int mode,nvs_handle_t*h){assert(!strcmp(n,"box3_weather"));(void)mode;*h=1;return 0;}
int nvs_get_blob(int n,const char*k,void*p,size_t*s){(void)n;(void)k;if(!disk.key[0])return -1;assert(*s==sizeof(disk));memcpy(p,&disk,sizeof(disk));return 0;}
int nvs_set_blob(int n,const char*k,const void*p,size_t s){(void)n;(void)k;assert(held&&s==sizeof(disk));if(!storage_error)memcpy(&disk,p,s);return storage_error;}
int nvs_commit(int n){(void)n;return storage_error;}
void nvs_close(int n){(void)n;}
static void finish(void){assert(job);void(*f)(void*)=job;job=NULL;f(NULL);}
int main(void){
 const char *key="0123456789abcdef0123456789abcdef";
 assert(weather_init()==0);assert(!state.configured&&!job);tick(NULL);assert(!job);
 assert(weather_configure("","110101")==ESP_ERR_INVALID_ARG);
 assert(weather_configure(key,"110101")==0&&job&&state.busy);assert(weather_refresh()==ESP_ERR_INVALID_STATE);finish();
 weather_status_t s;weather_snapshot(&s);assert(s.has_data&&!s.stale&&s.data.day_count==1&&http_calls==2);
 assert(weather_refresh()==ESP_ERR_TIMEOUT);tick(NULL);assert(!job);
 now+=COOLDOWN_US;http_error=1;assert(weather_refresh()==0);finish();weather_snapshot(&s);assert(s.has_data&&s.stale&&s.error);
 http_error=0;storage_error=-1;assert(weather_configure(key,"310101")!=0&&!strcmp(state.adcode,"110101")&&state.has_data);storage_error=0;
 now+=REFRESH_US;online=0;tick(NULL);assert(!job&&state.has_data);online=4;tick(NULL);assert(job);finish();weather_snapshot(&s);assert(!s.stale);
 now+=COOLDOWN_US;clear_during_fetch=1;int before=http_calls;assert(weather_refresh()==0);finish();weather_snapshot(&s);
 assert(http_calls==before+1&&!s.has_data&&!s.configured&&!s.busy&&!disk.key[0]);
 now+=COOLDOWN_US;online=0;assert(weather_configure(key,"110101")==0&&!job);online=4;create_error=1;tick(NULL);assert(!job&&state.error==ESP_ERR_NO_MEM);
 create_error=0;now+=COOLDOWN_US;tick(NULL);assert(job);finish();assert(state.has_data);
 /* Replace city before the queued worker executes; no old-city data survives. */
 now+=COOLDOWN_US;assert(weather_refresh()==0);assert(weather_configure("","310101")==0&&!state.has_data);finish();assert(!state.has_data&&!strcmp(state.adcode,"310101"));
 /* Accumulator refuses an overlarge response even if client perform ignores callback errors. */
 char body[4]={0};response_t r={.body=body,.used=RESPONSE_CAP,.deadline=now+1};esp_http_client_event_t e={.event_id=HTTP_EVENT_ON_DATA,.data_len=1,.data="x",.user_data=&r};assert(receive(&e)!=0&&r.overflow);
 puts("PASS weather worker: idle lifecycle, cooldown, automatic refresh, cache on error, storage rollback, clear during HTTP, city changes and overflow");
}
