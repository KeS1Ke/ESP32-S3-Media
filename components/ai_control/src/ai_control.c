#include "ai_control.h"
#include "ai_protocol.h"
#include "voice_control.h"
#include "voice_pcm.h"
#include "audio_input.h"
#include "media.h"
#include "wifi.h"
#include "plan_monitor.h"
#include "nvs.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define RESPONSE_CAP 8192
#define RECORD_SAMPLES (16000*8)
static SemaphoreHandle_t lock;
static ai_config_t config;
static ai_status_t status;
static uint32_t generation;
static bool stop_recording;
static char session_id[33];
static char previous[AI_TEXT_MAX+1], previous_reply[AI_REPLY_MAX+1];
typedef struct {uint32_t generation;bool record;char text[AI_TEXT_MAX+1];ai_config_t config;} job_t;
static void wipe(void *p,size_t n) {plan_monitor_secure_zero(p,n);}
static bool current(uint32_t gen)
{
    xSemaphoreTake(lock,portMAX_DELAY);bool yes=gen==generation;xSemaphoreGive(lock);return yes;
}
static void phase(uint32_t gen,ai_phase_t p)
{
    xSemaphoreTake(lock,portMAX_DELAY);if(gen==generation)status.phase=p;xSemaphoreGive(lock);
}
static esp_err_t store(const ai_config_t *c)
{
    nvs_handle_t h;esp_err_t e=nvs_open("box3_ai",NVS_READWRITE,&h);
    if(e!=ESP_OK)return e;
    e=nvs_set_blob(h,"config_v1",c,sizeof(*c));
    if(e==ESP_OK)e=nvs_commit(h);
    nvs_close(h);return e;
}
esp_err_t ai_control_init(void)
{
    if(lock)return ESP_OK;
    lock=xSemaphoreCreateMutex();if(!lock)return ESP_ERR_NO_MEM;
    strcpy(config.endpoint,AI_DEFAULT_URL);strcpy(config.model,AI_DEFAULT_MODEL);strcpy(config.asr_model,"whisper-1");
    ai_config_t *saved=calloc(1,sizeof(*saved));
    nvs_handle_t h;
    if(saved && nvs_open("box3_ai",NVS_READONLY,&h)==ESP_OK){
        size_t size=sizeof(*saved);
        if(nvs_get_blob(h,"config_v1",saved,&size)==ESP_OK && size==sizeof(*saved) && ai_config_valid(saved))config=*saved;
        nvs_close(h);
    }
    if(saved){wipe(saved,sizeof(*saved));free(saved);}
    for(int i=0;i<4;++i)snprintf(session_id+i*8,9,"%08lx",(unsigned long)esp_random());
    return ESP_OK;
}
void ai_control_snapshot(ai_status_t *out,ai_config_t *public_config)
{
    if(!lock){memset(out,0,sizeof(*out));out->error=ESP_ERR_INVALID_STATE;if(public_config)memset(public_config,0,sizeof(*public_config));return;}
    xSemaphoreTake(lock,portMAX_DELAY);
    *out=status;out->has_key=config.key[0]!=0;out->has_asr_key=config.asr_key[0]!=0;
    if(public_config){*public_config=config;wipe(public_config->key,sizeof(public_config->key));wipe(public_config->asr_key,sizeof(public_config->asr_key));}
    xSemaphoreGive(lock);
}
esp_err_t ai_control_configure(const ai_config_t *c)
{
    if(!lock)return ESP_ERR_INVALID_STATE;
    if(!ai_config_valid(c))return ESP_ERR_INVALID_ARG;
    ai_config_t *next=malloc(sizeof(*next));if(!next)return ESP_ERR_NO_MEM;*next=*c;
    xSemaphoreTake(lock,portMAX_DELAY);
    esp_err_t err=status.busy ? ESP_ERR_INVALID_STATE : ESP_OK;
    if(err==ESP_OK){
        if(!next->key[0] && !strcmp(next->endpoint,config.endpoint))strcpy(next->key,config.key);
        if(!next->asr_key[0] && !strcmp(next->asr_endpoint,config.asr_endpoint))strcpy(next->asr_key,config.asr_key);
        err=store(next);
        if(err==ESP_OK){wipe(&config,sizeof(config));config=*next;previous[0]=previous_reply[0]=0;}
    }
    xSemaphoreGive(lock);wipe(next,sizeof(*next));free(next);return err;
}
esp_err_t ai_control_clear(void)
{
    if(!lock)return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(lock,portMAX_DELAY);
    if(status.busy){xSemaphoreGive(lock);return ESP_ERR_INVALID_STATE;}
    nvs_handle_t h;esp_err_t e=nvs_open("box3_ai",NVS_READWRITE,&h);
    if(e==ESP_OK){e=nvs_erase_key(h,"config_v1");if(e==ESP_ERR_NVS_NOT_FOUND)e=ESP_OK;if(e==ESP_OK)e=nvs_commit(h);nvs_close(h);}
    if(e==ESP_OK){wipe(&config,sizeof(config));strcpy(config.endpoint,AI_DEFAULT_URL);strcpy(config.model,AI_DEFAULT_MODEL);strcpy(config.asr_model,"whisper-1");wipe(previous,sizeof(previous));wipe(previous_reply,sizeof(previous_reply));wipe(status.transcript,sizeof(status.transcript));wipe(status.reply,sizeof(status.reply));}
    xSemaphoreGive(lock);return e;
}
void ai_control_cancel(void)
{
    if(!lock)return;
    xSemaphoreTake(lock,portMAX_DELAY);++generation;stop_recording=true;
    status.phase=status.busy ? AI_CANCELLING : AI_IDLE;
    wipe(previous,sizeof(previous));wipe(previous_reply,sizeof(previous_reply));
    wipe(status.transcript,sizeof(status.transcript));wipe(status.reply,sizeof(status.reply));
    xSemaphoreGive(lock);
}
void ai_control_stop_recording(void)
{
    if(!lock)return;
    xSemaphoreTake(lock,portMAX_DELAY);stop_recording=true;xSemaphoreGive(lock);
}
/* No redirects or retries: keys stay at the configured host and commands never
   silently duplicate. Stream with bounded storage and a whole-request deadline. */
static esp_err_t post(job_t *job,const char *url,const char *key,const char *type,const char *body,size_t length,char **out)
{
    *out=NULL;
    char *response=calloc(1,RESPONSE_CAP+1);
    if(!response)return ESP_ERR_NO_MEM;
    char auth[AI_KEY_MAX+8];snprintf(auth,sizeof(auth),"Bearer %s",key);
    int64_t deadline=esp_timer_get_time()+30000000;
    esp_http_client_config_t cfg={.url=url,.method=HTTP_METHOD_POST,.timeout_ms=10000,
        .crt_bundle_attach=esp_crt_bundle_attach,.disable_auto_redirect=true,
        .buffer_size=1024,.buffer_size_tx=1024,.user_agent="box3-ai-music/1.0"};
    esp_http_client_handle_t client=esp_http_client_init(&cfg);
    esp_err_t err=client ? ESP_OK : ESP_ERR_NO_MEM;
    int code=0;size_t used=0;
    if(client){
        err=esp_http_client_set_header(client,"Authorization",auth);
        if(err==ESP_OK)err=esp_http_client_set_header(client,"Content-Type",type);
        if(err==ESP_OK)err=esp_http_client_set_header(client,"Accept-Encoding","identity");
        if(err==ESP_OK)err=esp_http_client_set_header(client,"x-opencode-session",session_id);
        if(err==ESP_OK && current(job->generation))err=esp_http_client_open(client,(int)length);
        else if(err==ESP_OK)err=ESP_ERR_INVALID_STATE;
        size_t sent=0;
        while(err==ESP_OK && sent<length){
            if(!current(job->generation)){err=ESP_ERR_INVALID_STATE;break;}
            if(esp_timer_get_time()>deadline){err=ESP_ERR_TIMEOUT;break;}
            size_t chunk=length-sent;if(chunk>2048)chunk=2048;
            int n=esp_http_client_write(client,body+sent,(int)chunk);
            if(n<=0){err=ESP_FAIL;break;}sent+=n;
        }
        if(err==ESP_OK){
            int64_t size=esp_http_client_fetch_headers(client);
            code=esp_http_client_get_status_code(client);
            if(size<0 || code<200 || code>=300)err=ESP_FAIL;
            else if(size>RESPONSE_CAP)err=ESP_ERR_INVALID_SIZE;
        }
        while(err==ESP_OK){
            if(!current(job->generation)){err=ESP_ERR_INVALID_STATE;break;}
            int64_t left=(deadline-esp_timer_get_time())/1000;
            if(left<=0){err=ESP_ERR_TIMEOUT;break;}
            esp_http_client_set_timeout_ms(client,left>10000 ? 10000 : (int)left);
            int n=esp_http_client_read(client,response+used,RESPONSE_CAP+1-used);
            if(n<0){err=ESP_FAIL;break;}
            if(n==0){if(!esp_http_client_is_complete_data_received(client))err=ESP_ERR_INVALID_RESPONSE;break;}
            used+=n;if(used>RESPONSE_CAP){err=ESP_ERR_INVALID_SIZE;break;}
        }
        esp_http_client_close(client);esp_http_client_cleanup(client);
    }
    wipe(auth,sizeof(auth));
    xSemaphoreTake(lock,portMAX_DELAY);if(job->generation==generation)status.http_status=code;xSemaphoreGive(lock);
    if(err==ESP_OK && !current(job->generation))err=ESP_ERR_INVALID_STATE;
    if(err==ESP_OK && (esp_timer_get_time()>deadline))err=ESP_ERR_TIMEOUT;
    if(err==ESP_OK && memchr(response,0,used))err=ESP_ERR_INVALID_RESPONSE;
    if(err==ESP_OK){response[used]=0;*out=response;}
    else{wipe(response,RESPONSE_CAP+1);free(response);}
    return err;
}
static esp_err_t transcribe(job_t *job)
{
    if(!voice_control_capture_claim())return ESP_ERR_INVALID_STATE;
    unsigned char *wav=heap_caps_malloc(44+RECORD_SAMPLES*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    int16_t *input=malloc(512*2*sizeof(int16_t));
    esp_err_t err=wav && input ? audio_input_start() : ESP_ERR_NO_MEM;
    unsigned used=0,settle=4410;voice_pcm_t pcm={0};
    uint64_t energy=0;int peak=0;
    int64_t deadline=esp_timer_get_time()+10000000;
    while(err==ESP_OK && used<RECORD_SAMPLES && current(job->generation)){
        xSemaphoreTake(lock,portMAX_DELAY);bool stop=stop_recording;xSemaphoreGive(lock);
        if(stop)break;
        if(esp_timer_get_time()>deadline){err=ESP_ERR_TIMEOUT;break;}
        size_t frames=0;esp_err_t read=audio_input_read(input,512,&frames);
        if(read!=ESP_OK && read!=ESP_ERR_TIMEOUT){err=read;break;}
        for(size_t i=0;i<frames && used<RECORD_SAMPLES;++i){
            if(settle){--settle;continue;}
            int16_t sample;
            if(voice_pcm_push(&pcm,input[i*2],&sample)){
                int amplitude=abs((int)sample);if(amplitude>peak)peak=amplitude;
                energy+=(int64_t)sample*sample;
                wav[44+used*2]=(uint16_t)sample&255;wav[45+used*2]=(uint16_t)sample>>8;++used;
            }
        }
    }
    esp_err_t stopped=audio_input_stop();
    if(stopped!=ESP_OK)err=stopped;
    /* Do not hand a still-running ADC to the offline recognizer. */
    if(stopped==ESP_OK)voice_control_capture_release();
    if(input){wipe(input,512*2*sizeof(int16_t));free(input);}
    if(!current(job->generation))err=ESP_ERR_INVALID_STATE;
    if(err==ESP_OK && (used<8000 || peak<128 || energy/(used ? used : 1)<32*32))err=ESP_ERR_INVALID_SIZE;
    char *body=NULL,*response=NULL;
    size_t length=0;
    if(err==ESP_OK){
        phase(job->generation,AI_TRANSCRIBING);ai_wav_header(wav,used);
        char boundary[48];snprintf(boundary,sizeof(boundary),"box3-%08lx%08lx",(unsigned long)esp_random(),(unsigned long)esp_random());
        char prefix[512],suffix[80],type[100];
        int n=snprintf(prefix,sizeof(prefix),"--%s\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n%s\r\n--%s\r\nContent-Disposition: form-data; name=\"response_format\"\r\n\r\njson\r\n--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"voice.wav\"\r\nContent-Type: audio/wav\r\n\r\n",boundary,job->config.asr_model,boundary,boundary);
        int tail=snprintf(suffix,sizeof(suffix),"\r\n--%s--\r\n",boundary);
        if(n<0 || (size_t)n>=sizeof(prefix))err=ESP_ERR_INVALID_SIZE;
        else{
            length=n+44+used*2+tail;body=heap_caps_malloc(length,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
            if(!body)err=ESP_ERR_NO_MEM;
            else{
                memcpy(body,prefix,n);memcpy(body+n,wav,44+used*2);memcpy(body+n+44+used*2,suffix,tail);
                snprintf(type,sizeof(type),"multipart/form-data; boundary=%s",boundary);
                err=post(job,job->config.asr_endpoint,job->config.asr_key,type,body,length,&response);
                if(err==ESP_OK && !ai_asr_response(response,job->text))err=ESP_ERR_INVALID_RESPONSE;
            }
        }
    }
    if(body){wipe(body,length);free(body);}
    if(response){wipe(response,RESPONSE_CAP+1);free(response);}
    if(wav){wipe(wav,44+RECORD_SAMPLES*2);free(wav);}
    return err;
}
static void worker(void *arg)
{
    job_t *job=arg;
    esp_err_t err=job->record ? transcribe(job) : ESP_OK;
    char *body=NULL,*response=NULL;
    ai_decision_t decision={0};
    if(err==ESP_OK && current(job->generation)){
        phase(job->generation,AI_THINKING);
        media_audio_info_t audio;media_audio_info(&audio);
        xSemaphoreTake(lock,portMAX_DELAY);
        if(job->generation==generation){
            strcpy(status.transcript,job->text);
            body=ai_chat_request(&job->config,job->text,previous,previous_reply,media_audio_volume(),audio.state,audio.count);
        }
        xSemaphoreGive(lock);
        err=body ? post(job,job->config.endpoint,job->config.key,"application/json",body,strlen(body),&response) : ESP_ERR_NO_MEM;
        if(err==ESP_OK && !ai_chat_response(response,&decision))err=ESP_ERR_INVALID_RESPONSE;
    }
    if(body){wipe(body,strlen(body));free(body);}
    if(response){wipe(response,RESPONSE_CAP+1);free(response);}
    /* Cancellation and action submission share the mutex. Never execute a late result. */
    xSemaphoreTake(lock,portMAX_DELAY);
    if(job->generation==generation){
        if(err==ESP_OK){
            bool accepted=true;
            switch(decision.action){
            case AI_PLAY:accepted=media_audio_control(MEDIA_AUDIO_PLAY);break;
            case AI_PAUSE:accepted=media_audio_control(MEDIA_AUDIO_PAUSE);break;
            case AI_NEXT:accepted=media_audio_control(MEDIA_AUDIO_NEXT);break;
            case AI_PREVIOUS:accepted=media_audio_control(MEDIA_AUDIO_PREV);break;
            case AI_VOLUME:media_audio_set_volume(decision.value);break;
            case AI_NONE:break;
            }
            if(!accepted)err=ESP_ERR_INVALID_STATE;
            else{
                strcpy(previous,job->text);strcpy(previous_reply,decision.reply);
                snprintf(status.reply,sizeof(status.reply),"%s",decision.action==AI_NONE ? decision.reply :
                    decision.action==AI_VOLUME ? "音量已调整。" : "音乐指令已提交，请查看实际播放状态。");
            }
        }
        status.error=err;status.phase=err==ESP_OK ? AI_DONE : AI_ERROR;
    } else {status.phase=AI_IDLE;status.error=ESP_OK;}
    status.busy=false;++status.sequence;
    xSemaphoreGive(lock);
    wipe(&decision,sizeof(decision));wipe(job,sizeof(*job));free(job);vTaskDelete(NULL);
}
esp_err_t ai_control_submit(const char *text)
{
    if(!lock)return ESP_ERR_INVALID_STATE;
    if(text && (!text[0] || strlen(text)>AI_TEXT_MAX))return ESP_ERR_INVALID_ARG;
    wifi_status_t wifi;wifi_get_status(&wifi);
    if(wifi.state!=WIFI_ST_CONNECTED)return ESP_ERR_INVALID_STATE;
    job_t *job=calloc(1,sizeof(*job));if(!job)return ESP_ERR_NO_MEM;
    xSemaphoreTake(lock,portMAX_DELAY);
    if(status.busy || !config.key[0] || (!text && (!config.asr_key[0] || !config.asr_endpoint[0]))){
        xSemaphoreGive(lock);free(job);return ESP_ERR_INVALID_STATE;
    }
    job->generation=++generation;job->record=text==NULL;job->config=config;
    if(text)strcpy(job->text,text);
    stop_recording=false;status.busy=true;status.error=ESP_OK;status.http_status=0;
    status.phase=text ? AI_THINKING : AI_RECORDING;status.transcript[0]=status.reply[0]=0;
    esp_err_t err=ESP_OK;
    if(xTaskCreate(worker,"ai_music",8192,job,3,NULL)!=pdPASS){
        status.busy=false;status.phase=AI_ERROR;status.error=err=ESP_ERR_NO_MEM;wipe(job,sizeof(*job));free(job);
    }
    xSemaphoreGive(lock);return err;
}
const char *ai_control_phase_text(ai_phase_t phase)
{
    static const char *names[]={"Ready - configure on phone","Recording (8s max)","Transcribing...","Thinking...","Done - see phone","AI error - see phone","Cancelling..."};
    return phase>=AI_IDLE && phase<=AI_CANCELLING ? names[phase] : "AI unavailable";
}
