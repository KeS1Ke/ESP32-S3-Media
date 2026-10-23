"""Host tests use production AI protocol, HTTP handler, and asynchronous worker."""
from pathlib import Path
import os, re, subprocess, tempfile
from run_voice_tests import ROOT, function, run


def main():
    directory=os.environ.get('CJSON_SRC')
    if not directory:
        raise SystemExit('Set CJSON_SRC to a directory containing cJSON.c and cJSON.h.')
    cjson=Path(directory)
    with tempfile.TemporaryDirectory(prefix='box3-ai-') as tmp:
        w=Path(tmp)
        (w/'esp_err.h').write_text('''#pragma once
 typedef int esp_err_t;
 #define ESP_OK 0
 #define ESP_FAIL -1
 #define ESP_ERR_INVALID_ARG 258
 #define ESP_ERR_INVALID_STATE 259
 #define ESP_ERR_INVALID_SIZE 260
 #define ESP_ERR_NO_MEM 257
 #define ESP_ERR_INVALID_RESPONSE 264
 #define ESP_ERR_TIMEOUT 263
 ''')
        includes=[str(w),'components/ai_control/include','components/ai_control/src',str(cjson)]
        run(w,'protocol',[ROOT/'tests/test_ai_protocol.c',ROOT/'components/ai_control/src/ai_protocol.c',cjson/'cJSON.c'],includes)
        worker_test(w,cjson,includes)
        http_test(w,cjson,includes)


def worker_test(w,cjson,includes):
    # SDK declarations used by the actual worker; mocks live in test_ai_worker.c.
    headers={
    'freertos/FreeRTOS.h': '#pragma once\n#define portMAX_DELAY 0\n#define pdPASS 1\n',
    'freertos/semphr.h': '#pragma once\ntypedef int SemaphoreHandle_t;\nint xSemaphoreCreateMutex(void);\nvoid xSemaphoreTake(int,int);\nvoid xSemaphoreGive(int);\n',
    'freertos/task.h': '#pragma once\nint xTaskCreate(void (*)(void*),const char*,int,void*,int,void*);\nvoid vTaskDelete(void*);\n',
    'voice_control.h': '#pragma once\n#include <stdbool.h>\nbool voice_control_capture_claim(void);\nvoid voice_control_capture_release(void);\n',
    'audio_input.h': '#pragma once\n#include <stddef.h>\n#include <stdint.h>\nint audio_input_start(void);\nint audio_input_stop(void);\nint audio_input_read(int16_t*,size_t,size_t*);\n',
    'media.h': '#pragma once\n#include <stdbool.h>\ntypedef enum {MEDIA_AUDIO_PLAY,MEDIA_AUDIO_PAUSE,MEDIA_AUDIO_NEXT,MEDIA_AUDIO_PREV} media_audio_action_t;\ntypedef struct {int state,count;} media_audio_info_t;\nvoid media_audio_info(media_audio_info_t*);\nint media_audio_volume(void);\nbool media_audio_control(media_audio_action_t);\nvoid media_audio_set_volume(int);\n',
    'wifi.h': '#pragma once\n#define WIFI_ST_CONNECTED 4\ntypedef struct {int state;} wifi_status_t;\nvoid wifi_get_status(wifi_status_t*);\n',
    'plan_monitor.h': '#pragma once\n#include <stddef.h>\nvoid plan_monitor_secure_zero(void*,size_t);\n',
    'nvs.h': '#pragma once\n#include <stddef.h>\n#define NVS_READONLY 0\n#define NVS_READWRITE 1\n#define ESP_ERR_NVS_NOT_FOUND 100\ntypedef int nvs_handle_t;\nint nvs_open(const char*,int,nvs_handle_t*);\nint nvs_get_blob(int,const char*,void*,size_t*);\nint nvs_set_blob(int,const char*,const void*,size_t);\nint nvs_erase_key(int,const char*);\nint nvs_commit(int);\nvoid nvs_close(int);\n',
    'esp_heap_caps.h': '#pragma once\n#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\nvoid *heap_caps_malloc(size_t,int);\n',
    'esp_random.h': '#pragma once\n#include <stdint.h>\nuint32_t esp_random(void);\n',
    'esp_timer.h': '#pragma once\n#include <stdint.h>\nint64_t esp_timer_get_time(void);\n',
    'esp_crt_bundle.h': '#pragma once\nvoid esp_crt_bundle_attach(void);\n',
    'esp_http_client.h': '''#pragma once
#include <stdbool.h>
#include <stdint.h>
#define HTTP_METHOD_POST 1
typedef struct {const char *url;int method,timeout_ms;void(*crt_bundle_attach)(void);bool disable_auto_redirect;int buffer_size,buffer_size_tx;const char *user_agent;} esp_http_client_config_t;
typedef void *esp_http_client_handle_t;
void *esp_http_client_init(const esp_http_client_config_t*);
int esp_http_client_set_header(void*,const char*,const char*);
int esp_http_client_open(void*,int);
int esp_http_client_write(void*,const char*,int);
int64_t esp_http_client_fetch_headers(void*);
int esp_http_client_get_status_code(void*);
bool esp_http_client_is_complete_data_received(void*);
int esp_http_client_set_timeout_ms(void*,int);
int esp_http_client_read(void*,char*,int);
void esp_http_client_close(void*);
void esp_http_client_cleanup(void*);
'''}
    for name,content in headers.items():
        p=w/name;p.parent.mkdir(exist_ok=True,parents=True);p.write_text(content)
    run(w,'worker',[ROOT/'tests/test_ai_worker.c',ROOT/'components/ai_control/src/ai_protocol.c',ROOT/'components/voice_control/src/voice_pcm.c',cjson/'cJSON.c'],[*includes,'components/voice_control/include'])


def http_test(w,cjson,includes):
    from run_remote_tests import server_source
    s=server_source();s=s[:s.index('int main(void)')]
    s=re.sub(r'^#define ESP_(?:OK|FAIL|ERR_\w+) .*\n','',s,flags=re.M)
    s='#include \"esp_err.h\"\n'+s
    s=s.replace('static void ai_control_cancel(void){}','static void ai_control_cancel(void);')
    s+='''
#include "ai_control.h"
static int ai_submitted,ai_cancelled,ai_configured;
static ai_config_t ai_saved;
static void ai_control_cancel(void){++ai_cancelled;}
void ai_control_stop_recording(void){}
int ai_control_clear(void){return ESP_OK;}
int ai_control_submit(const char *text){assert(held);if(text && strlen(text)>AI_TEXT_MAX)return ESP_ERR_INVALID_ARG;++ai_submitted;return ESP_OK;}
int ai_control_configure(const ai_config_t *c){assert(held);ai_saved=*c;++ai_configured;return ESP_OK;}
void ai_control_snapshot(ai_status_t *s,ai_config_t *c){*s=(ai_status_t){.has_key=true};*c=(ai_config_t){.endpoint=AI_DEFAULT_URL,.model=AI_DEFAULT_MODEL};}
'''
    for name in ['ai_config_field','ai_command','ai_snapshot']:
        s+='\n'+function('components/remote_control/src/remote_control.c',name)
    s+=r'''
int main(void){
 const char *auth="Bearer 0123456789abcdef0123456789abcdef";
 strcpy(token,"0123456789abcdef0123456789abcdef");status.enabled=status.running=status.paired=true;
 httpd_req_t r=request("{\"action\":\"record\"}");ai_command(&r);assert(!strcmp(r.code,"401 Unauthorized")&&!ai_submitted);
 r=request("{\"action\":\"record\"}");r.auth=auth;r.origin="http://evil.example";ai_command(&r);assert(!strcmp(r.code,"403 Forbidden")&&!ai_submitted);
 r=request("{\"action\":\"record\"}");r.auth=auth;ai_command(&r);assert(!strcmp(r.code,"202 Accepted")&&ai_submitted==1);
 r=request("{\"action\":\"record\"} garbage");r.auth=auth;ai_command(&r);assert(!strcmp(r.code,"400 Bad Request")&&ai_submitted==1);
 r=request("{\"action\":\"record\\u0000\"}");r.auth=auth;ai_command(&r);assert(!strcmp(r.code,"400 Bad Request"));
 r=request("{\"action\":\"configure\",\"endpoint\":\"https://example.com/chat\",\"model\":\"m\",\"key\":\"secret-ai\",\"asr_endpoint\":\"\",\"asr_model\":\"\",\"asr_key\":\"\"}");r.auth=auth;ai_command(&r);assert(ai_configured==1&&!strcmp(ai_saved.key,"secret-ai"));
 r=request("");r.auth=auth;ai_snapshot(&r);assert(!strcmp(r.code,"200 OK")&&!strstr(r.response,"secret-ai")&&strstr(r.response,"has_key"));
 r=request("{\"action\":\"record\"}");r.auth=auth;revoke_on_read=true;ai_command(&r);assert(!strcmp(r.code,"401 Unauthorized")&&ai_submitted==1);
 puts("PASS AI HTTP: pairing, Origin, strict bodies, config handoff, no key echo, commit-time revocation");
}
'''
    # Stub auth fixture uses a local function with external name; align declaration.
    s=s.replace('static void ai_control_cancel(void);','void ai_control_cancel(void);').replace('static void ai_control_cancel(void){','void ai_control_cancel(void){')
    # Existing fixture includes helpers unused in this focused translation unit.
    source=w/'http.c';source.write_text(s)
    subprocess.run(['cc','-std=c17','-Wno-unused-function',*['-I'+str(ROOT/p) for p in [*includes,'components/remote_control/src']],str(source),str(ROOT/'components/remote_control/src/remote_protocol.c'),str(cjson/'cJSON.c'),'-lm','-o',str(w/'http')],check=True)
    subprocess.run([str(w/'http')],check=True)

if __name__=='__main__':main()
