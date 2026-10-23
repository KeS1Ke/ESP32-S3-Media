/* Compile the actual worker against deterministic task, NVS, microphone and HTTP mocks. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../components/ai_control/src/ai_control.c"
static int held,network=4,actions,last_action,volume=25,save_error,http_code=200;
static bool create_ok=true,mic_available=true,mic_owned,cancel_on_read,oversize,truncated;
static int mic_opened,mic_closed,posts,mic_sample=1000;
static int64_t now;
static void (*scheduled)(void*);static void *scheduled_arg;
static ai_config_t saved_config;
static char sent_body[300000],sent_auth[300],sent_url[300];
static size_t sent_size,read_at;
static const char *reply_body;
static const char *chat="{\"choices\":[{\"finish_reason\":\"stop\",\"message\":{\"content\":\"{\\\"action\\\":\\\"next\\\",\\\"reply\\\":\\\"好的\\\"}\"}}]}";
int xSemaphoreCreateMutex(void){return 1;}
void xSemaphoreTake(int x,int y){(void)x;(void)y;assert(!held);held=1;}
void xSemaphoreGive(int x){(void)x;assert(held);held=0;}
int xTaskCreate(void (*fn)(void*),const char*n,int stack,void *arg,int priority,void *handle)
{(void)n;(void)stack;(void)priority;(void)handle;assert(held);if(!create_ok)return 0;scheduled=fn;scheduled_arg=arg;return pdPASS;}
void vTaskDelete(void *x){(void)x;}
void plan_monitor_secure_zero(void*p,size_t n){memset(p,0,n);}
void *heap_caps_malloc(size_t n,int caps){(void)caps;return malloc(n);}
uint32_t esp_random(void){return 1234;}
int64_t esp_timer_get_time(void){return now;}
void wifi_get_status(wifi_status_t*s){s->state=network;}
void media_audio_info(media_audio_info_t*s){*s=(media_audio_info_t){.state=1,.count=3};}
int media_audio_volume(void){return volume;}
bool media_audio_control(media_audio_action_t a){assert(held);++actions;last_action=a;return true;}
void media_audio_set_volume(int v){assert(held);volume=v;}
bool voice_control_capture_claim(void){if(!mic_available||mic_owned)return false;mic_owned=true;return true;}
void voice_control_capture_release(void){assert(mic_owned);mic_owned=false;}
int audio_input_start(void){assert(mic_owned);++mic_opened;return ESP_OK;}
int audio_input_stop(void){++mic_closed;return ESP_OK;}
int audio_input_read(int16_t*p,size_t frames,size_t *out){assert(mic_owned);for(size_t i=0;i<frames*2;++i)p[i]=mic_sample;*out=frames;now+=11610;return ESP_OK;}
int nvs_open(const char*n,int mode,nvs_handle_t *h){assert(!strcmp(n,"box3_ai"));*h=1;return mode==NVS_READONLY ? ESP_ERR_NVS_NOT_FOUND : ESP_OK;}
int nvs_get_blob(int h,const char*k,void *out,size_t*n){(void)h;(void)k;(void)out;(void)n;return ESP_ERR_NVS_NOT_FOUND;}
int nvs_set_blob(int h,const char*k,const void*c,size_t n){(void)h;assert(!strcmp(k,"config_v1"));assert(n==sizeof(saved_config));if(save_error)return save_error;memcpy(&saved_config,c,n);return ESP_OK;}
int nvs_erase_key(int h,const char*k){(void)h;(void)k;return ESP_OK;}
int nvs_commit(int h){(void)h;return save_error;}
void nvs_close(int h){(void)h;}
void esp_crt_bundle_attach(void){}
void *esp_http_client_init(const esp_http_client_config_t*c){assert(c->disable_auto_redirect&&c->crt_bundle_attach);strcpy(sent_url,c->url);return (void*)1;}
int esp_http_client_set_header(void*c,const char*k,const char*v){(void)c;if(!strcmp(k,"Authorization"))strcpy(sent_auth,v);return ESP_OK;}
int esp_http_client_open(void*c,int len){(void)c;assert(len>0);++posts;sent_size=read_at=0;reply_body=strstr(sent_url,"/asr")?"{\"text\":\"帮我换下一首\"}":chat;return ESP_OK;}
int esp_http_client_write(void*c,const char*p,int n){(void)c;assert(sent_size+n<sizeof(sent_body));memcpy(sent_body+sent_size,p,n);sent_size+=n;sent_body[sent_size]=0;return n;}
int64_t esp_http_client_fetch_headers(void*c){(void)c;return oversize ? RESPONSE_CAP+1 : strlen(reply_body);}
int esp_http_client_get_status_code(void*c){(void)c;return http_code;}
/* All raw bytes may arrive while headers are parsed; still must drain buffered body. */
bool esp_http_client_is_complete_data_received(void*c){(void)c;return !truncated;}
int esp_http_client_set_timeout_ms(void*c,int ms){(void)c;assert(ms>0);return ESP_OK;}
int esp_http_client_read(void*c,char*out,int cap){(void)c;if(cancel_on_read){cancel_on_read=false;ai_control_cancel();}size_t n=strlen(reply_body)-read_at;if(n>(size_t)cap)n=cap;if(n>17)n=17;memcpy(out,reply_body+read_at,n);read_at+=n;return n;}
void esp_http_client_close(void*c){(void)c;}
void esp_http_client_cleanup(void*c){(void)c;}
static void run_job(void){assert(scheduled);void(*fn)(void*)=scheduled;void*arg=scheduled_arg;scheduled=NULL;fn(arg);assert(!held);}
int main(void)
{
 assert(ai_control_init()==ESP_OK);
 ai_status_t state;ai_config_t public;
 ai_control_snapshot(&state,&public);assert(!state.has_key&&!public.key[0]&&!strcmp(public.endpoint,AI_DEFAULT_URL));
 assert(ai_control_submit("播放")==ESP_ERR_INVALID_STATE);
 ai_config_t c={.endpoint=AI_DEFAULT_URL,.model=AI_DEFAULT_MODEL,.key="secret-ai",.asr_endpoint="https://example.com/asr",.asr_model="whisper-1",.asr_key="secret-asr"};
 assert(ai_control_configure(&c)==ESP_OK);ai_control_snapshot(&state,&public);assert(state.has_key&&state.has_asr_key&&!public.key[0]&&!public.asr_key[0]);
 save_error=99;strcpy(c.key,"replacement");assert(ai_control_configure(&c)==99);save_error=0;assert(!strcmp(config.key,"secret-ai"));strcpy(c.key,"secret-ai");
 assert(ai_control_submit("换下一首")==ESP_OK);assert(ai_control_submit("再来")==ESP_ERR_INVALID_STATE);
 assert(ai_control_configure(&c)==ESP_ERR_INVALID_STATE);run_job();assert(actions==1&&last_action==MEDIA_AUDIO_NEXT);
 assert(!strcmp(sent_auth,"Bearer secret-ai")&&!strstr(sent_body,"secret-ai"));
 ai_control_snapshot(&state,NULL);assert(!state.busy&&state.phase==AI_DONE&&state.transcript[0]);
 assert(ai_control_submit("再换一首")==ESP_OK);ai_control_cancel();run_job();assert(actions==1&&status.phase==AI_IDLE&&!previous[0]);
 assert(ai_control_submit("再换一首")==ESP_OK);cancel_on_read=true;run_job();assert(actions==1&&status.phase==AI_IDLE);
 http_code=401;assert(ai_control_submit("播放")==ESP_OK);run_job();assert(actions==1&&status.http_status==401&&status.phase==AI_ERROR);http_code=200;
 oversize=true;assert(ai_control_submit("播放")==ESP_OK);run_job();assert(actions==1&&status.error==ESP_ERR_INVALID_SIZE);oversize=false;
 truncated=true;assert(ai_control_submit("播放")==ESP_OK);run_job();assert(actions==1&&status.phase==AI_ERROR);truncated=false;
 chat="{\"choices\":[{\"finish_reason\":\"stop\",\"message\":{\"content\":\"{\\\"action\\\":\\\"delete\\\",\\\"reply\\\":\\\"x\\\"}\"}}]}";
 assert(ai_control_submit("delete")==ESP_OK);run_job();assert(actions==1&&status.error==ESP_ERR_INVALID_RESPONSE);
 chat="{\"choices\":[{\"finish_reason\":\"stop\",\"message\":{\"content\":\"{\\\"action\\\":\\\"play\\\",\\\"reply\\\":\\\"好的\\\"}\"}}]}";
 mic_available=false;int count=posts;assert(ai_control_submit(NULL)==ESP_OK);run_job();assert(posts==count&&!mic_opened&&status.phase==AI_ERROR);mic_available=true;
 assert(ai_control_submit(NULL)==ESP_OK);run_job();assert(mic_opened==1&&mic_closed==1&&!mic_owned);assert(posts==count+2&&actions==2&&last_action==MEDIA_AUDIO_PLAY);assert(!strcmp(status.transcript,"帮我换下一首"));
 mic_sample=0;count=posts;assert(ai_control_submit(NULL)==ESP_OK);run_job();assert(posts==count&&status.error==ESP_ERR_INVALID_SIZE&&!mic_owned);mic_sample=1000;
 create_ok=false;assert(ai_control_submit("播放")==ESP_ERR_NO_MEM&&!status.busy);create_ok=true;
 c.key[0]=0;strcpy(c.endpoint,"https://different.example.com/chat");assert(ai_control_configure(&c)==ESP_OK);assert(!config.key[0]);assert(ai_control_submit("播放")==ESP_ERR_INVALID_STATE);
 assert(ai_control_clear()==ESP_OK);assert(!config.key[0]&&!config.asr_key[0]&&!status.transcript[0]);
 puts("PASS actual AI worker: NVS rollback, no key echo/cross-host reuse, bounded HTTPS, cached body, ASR/mic cleanup, cancellation and allowlist execution");
}
