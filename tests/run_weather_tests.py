"""Host tests for the production Amap parser and authenticated HTTP handlers."""
from pathlib import Path
import os, re, subprocess, tempfile
from run_voice_tests import ROOT, function, run
from run_remote_tests import server_source

with tempfile.TemporaryDirectory(prefix='box3-weather-') as tmp:
    w=Path(tmp); cjson=Path(os.environ['CJSON_SRC'])
    (w/'esp_err.h').write_text('''#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 258
#define ESP_ERR_INVALID_STATE 259
#define ESP_ERR_INVALID_SIZE 260
#define ESP_ERR_NO_MEM 257
#define ESP_ERR_TIMEOUT 263
''')
    includes=[str(w),'components/weather/include','components/weather/src',str(cjson)]
    run(w,'parse',[ROOT/'tests/test_weather_parse.c',ROOT/'components/weather/src/weather_parse.c',cjson/'cJSON.c'],includes)
    for header in ['wifi.h','nvs.h','esp_http_client.h','esp_crt_bundle.h','esp_timer.h',
                   'freertos/FreeRTOS.h','freertos/semphr.h','freertos/task.h','freertos/timers.h']:
        path=w/header;path.parent.mkdir(parents=True,exist_ok=True)
        path.write_text('#include "weather_sdk_stubs.h"\n')
    run(w,'worker',[ROOT/'tests/test_weather_worker.c',ROOT/'components/weather/src/weather_parse.c',cjson/'cJSON.c'],[*includes,'tests'])
    s=server_source().split('int main(void)')[0]
    s=re.sub(r'^#define ESP_(?:OK|FAIL|ERR_\w+) .*\n','',s,flags=re.M)
    s='#include "esp_err.h"\n#include "weather.h"\n'+s
    s+='''
static int configured,cleared,refreshed,result;
esp_err_t weather_configure(const char *key,const char *city){assert(held);assert(!strcmp(key,"0123456789abcdef0123456789abcdef"));assert(!strcmp(city,"110101"));++configured;return result;}
esp_err_t weather_clear(void){assert(held);++cleared;return result;}
esp_err_t weather_refresh(void){assert(held);++refreshed;return result;}
void weather_snapshot(weather_status_t *s){*s=(weather_status_t){.configured=true,.adcode="110101"};}
'''
    for name in ['weather_get','weather_post']:
        s+='\n'+function('components/remote_control/src/remote_control.c',name)
    s+=r'''
int main(void){
 const char *auth="Bearer 0123456789abcdef0123456789abcdef";
 strcpy(token,"0123456789abcdef0123456789abcdef");status.enabled=status.running=status.paired=true;
 httpd_req_t r=request("{\"action\":\"refresh\"}");weather_post(&r);assert(!strcmp(r.code,"401 Unauthorized")&&!refreshed);
 r=request("{\"action\":\"refresh\"}");r.auth=auth;r.origin="http://evil.example";weather_post(&r);assert(!strcmp(r.code,"403 Forbidden")&&!refreshed);
 r=request("{\"action\":\"refresh\"}");r.auth=auth;weather_post(&r);assert(!strcmp(r.code,"202 Accepted")&&refreshed==1);
 result=ESP_ERR_TIMEOUT;r=request("{\"action\":\"refresh\"}");r.auth=auth;weather_post(&r);assert(!strcmp(r.code,"429 Too Many Requests"));result=0;
 r=request("{\"action\":\"clear\"}");r.auth=auth;weather_post(&r);assert(!strcmp(r.code,"400 Bad Request")&&!cleared);
 r=request("{\"action\":\"clear\",\"confirm\":true}");r.auth=auth;weather_post(&r);assert(!strcmp(r.code,"202 Accepted")&&cleared==1);
 r=request("{\"action\":\"configure\",\"key\":\"0123456789abcdef0123456789abcdef\",\"adcode\":\"110101\"}");r.auth=auth;weather_post(&r);assert(!strcmp(r.code,"202 Accepted")&&configured==1);
 r=request("{\"action\":\"refresh\"} garbage");r.auth=auth;weather_post(&r);assert(!strcmp(r.code,"400 Bad Request"));
 r=request("{\"action\":\"refresh\\u0000\"}");r.auth=auth;weather_post(&r);assert(!strcmp(r.code,"400 Bad Request"));
 r=request("");r.auth=auth;weather_get(&r);assert(!strcmp(r.code,"200 OK")&&!strstr(r.response,token)&&strstr(r.response,"adcode"));
 r=request("{\"action\":\"refresh\"}");r.auth=auth;revoke_on_read=true;weather_post(&r);assert(!strcmp(r.code,"401 Unauthorized")&&refreshed==2);
 puts("PASS weather HTTP: pairing, Origin, revocation, strict bodies, cooldown, clear confirmation, no key echo");
}
'''
    path=w/'http.c';path.write_text(s)
    subprocess.run(['cc','-std=c17','-Wno-unused-function',*['-I'+str(ROOT/p) for p in [*includes,'components/remote_control/src']],str(path),str(ROOT/'components/remote_control/src/remote_protocol.c'),str(cjson/'cJSON.c'),'-o',str(w/'http')],check=True)
    subprocess.run([str(w/'http')],check=True)
