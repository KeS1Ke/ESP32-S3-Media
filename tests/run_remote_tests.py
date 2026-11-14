"""Host tests for actual HTTP guard/dispatch functions; no ESP compilation."""
from pathlib import Path
import os
import subprocess
import tempfile
from run_voice_tests import ROOT, function, run


def server_source():
    source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "remote_protocol.h"
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_SIZE 1
#define ESP_ERR_TIMEOUT 2
#define ESP_ERR_INVALID_STATE 3
#define ESP_ERR_NO_MEM 4
#define ESP_ERR_INVALID_ARG 5
#define pdPASS 1
#define portMAX_DELAY 0
typedef struct {bool enabled,running,paired; int error; char address[48],pin[7];} remote_status_t;
static int lock=1,held;
static void *worker=(void *)1, *server;
static remote_status_t status;
static uint32_t generation;
static char token[33];
static unsigned bad_pins;
static int64_t locked_until, now, privacy_until;
static bool privacy_dark, privacy_uncertain;
static int backlight_error;
static bool backlight=true;
static int board_lcd_backlight(bool on){if(backlight_error)return backlight_error;backlight=on;return ESP_OK;}
static int64_t esp_timer_get_time(void){return now;}
static void xSemaphoreTake(int x,int y){(void)x;(void)y;assert(!held);held=1;}
static void xSemaphoreGive(int x){(void)x;assert(held);held=0;}
static void xTaskNotifyGive(void *x){(void)x;assert(held);}
static bool create_ok=true;
static void remote_worker(void *arg){(void)arg;}
static int xTaskCreate(void (*fn)(void *),const char *name,int size,void *arg,int priority,void **handle)
{(void)fn;(void)name;(void)size;(void)arg;(void)priority;assert(held);if(!create_ok)return 0;*handle=(void *)1;return pdPASS;}
typedef struct {const char *host,*origin,*auth,*body,*uri; size_t content_len,offset; int recv_limit; char code[40],response[768];} httpd_req_t;
static size_t httpd_req_get_hdr_value_len(httpd_req_t *r,const char *name){return !strcmp(name,"Origin") && r->origin ? strlen(r->origin):0;}
static int httpd_req_get_hdr_value_str(httpd_req_t *r,const char *name,char *out,size_t cap){const char *v=!strcmp(name,"Host")?r->host:!strcmp(name,"Origin")?r->origin:r->auth;if(!v||strlen(v)>=cap)return -1;strcpy(out,v);return ESP_OK;}
static bool revoke_on_read;
static int httpd_req_recv(httpd_req_t *r,char *out,size_t len){if(revoke_on_read)status.enabled=false;if(r->recv_limit<0)return -1;if(r->recv_limit>0&&len>(size_t)r->recv_limit)len=r->recv_limit;memcpy(out,r->body+r->offset,len);r->offset+=len;return (int)len;}
static void httpd_resp_set_status(httpd_req_t *r,const char *code){snprintf(r->code,sizeof(r->code),"%s",code);}
static void httpd_resp_set_type(httpd_req_t *r,const char *type){(void)r;(void)type;}
static void httpd_resp_set_hdr(httpd_req_t *r,const char *key,const char *value){(void)r;(void)key;(void)value;}
static int httpd_resp_sendstr(httpd_req_t *r,const char *body){snprintf(r->response,sizeof(r->response),"%s",body);return ESP_OK;}
static bool interface_host(const char *key,char *host,size_t cap){snprintf(host,cap,"%s",!strcmp(key,"WIFI_STA_DEF")?"192.168.43.123:8080":"192.168.4.1:8080");return true;}
typedef enum{MEDIA_AUDIO_PLAY,MEDIA_AUDIO_PAUSE,MEDIA_AUDIO_NEXT,MEDIA_AUDIO_PREV} media_audio_action_t;
static void remote_device_cancel(void){}
static void remote_reminder_clear(void){}
static void ai_control_cancel(void){}
static int camera_remote;
static int media_camera_remote(bool enabled){assert(held);camera_remote=enabled;return ESP_OK;}
static int actions,volume,voice,captures; static bool accept=true;
static bool media_audio_control(media_audio_action_t a){(void)a;assert(held);if(accept)++actions;return accept;}
static void media_audio_set_volume(int v){assert(held);volume=v;}
static int voice_control_enable(bool v){assert(held);voice=v;return ESP_OK;}
static int media_camera_capture(void){assert(held);++captures;return accept?ESP_OK:1;}
'''
    for name in ['privacy_update','host_allowed','reply','authorized','body_read','pair','privacy','command','server_ready','retire_if_idle','remote_control_enable']:
        source += '\n'+function('components/remote_control/src/remote_control.c',name)
    source += r'''
#include <stdlib.h>
#include "cJSON.h"
#define PLAN_ID_OPENCODE_GO "opencode_go"
#define USAGE_API_KEY_MAX 256
#define USAGE_API_KEY_MIN 8
#define CMD_SET 1
static int key_submissions, key_failure;
static char saved_key[257];
typedef struct {bool has_key,key_pending,busy;int key_error,result;} plan_monitor_info_t;
static void plan_monitor_info(plan_monitor_info_t *p){*p=(plan_monitor_info_t){.has_key=true};}
static int plan_enqueue(int cmd,const char *key,size_t len){(void)cmd;assert(held);if(key_failure)return key_failure;memcpy(saved_key,key,len);saved_key[len]=0;++key_submissions;return ESP_OK;}
static int plan_monitor_clear_key(void){assert(held);if(key_failure)return key_failure;saved_key[0]=0;++key_submissions;return ESP_OK;}
static void plan_monitor_secure_zero(void *p,size_t n){memset(p,0,n);}
#define request plan_enqueue
'''
    source += function('components/plan_monitor/src/plan_control.c','plan_monitor_set_key')
    source += '\n#undef request\n'
    code=(ROOT/'components/remote_control/src/remote_control.c').read_text()
    a=code.index('typedef struct {\n    const char *id, *name;')
    b=code.index('static bool paired_request',a)
    source += code[a:b]
    for name in ['paired_request','plan_list','find_plan_action','plan_change']:
        source += '\n'+function('components/remote_control/src/remote_control.c',name)
    return source+r'''
static httpd_req_t request(const char *body){return (httpd_req_t){.host="192.168.43.123:8080",.body=body,.content_len=strlen(body)};}
int main(void){
    httpd_req_t r=request("123456");
    pair(&r);assert(!strcmp(r.code,"409 Conflict"));
    status.enabled=status.running=true;strcpy(status.pin,"123456");strcpy(token,"0123456789abcdef0123456789abcdef");
    r=request("123456");r.host="evil.example:8080";pair(&r);assert(!strcmp(r.code,"403 Forbidden"));
    r=request("123456");r.origin="http://evil.example";pair(&r);assert(!strcmp(r.code,"403 Forbidden"));
    r=request("123456");r.origin="null";pair(&r);assert(!strcmp(r.code,"403 Forbidden"));
    for(int i=0;i<5;++i){r=request("000000");pair(&r);assert(!status.paired);}
    assert(!strcmp(r.code,"429 Too Many Requests"));
    r=request("123456");pair(&r);assert(!strcmp(r.code,"429 Too Many Requests"));
    now=60000000;r=request("123456");r.recv_limit=1;r.origin="http://192.168.43.123:8080";pair(&r);
    assert(!strcmp(r.code,"200 OK")&&status.paired&&!status.pin[0]);
    assert(strstr(r.response,token));
    r=request("123456");pair(&r);assert(!strcmp(r.code,"409 Conflict"));
    r=request("play");command(&r);assert(!strcmp(r.code,"401 Unauthorized")&&actions==0);
    const char *auth="Bearer 0123456789abcdef0123456789abcdef";
    r=request("on");privacy(&r);assert(!strcmp(r.code,"401 Unauthorized")&&backlight);
    r=request("on");r.auth=auth;r.origin="http://evil.example";privacy(&r);assert(!strcmp(r.code,"403 Forbidden")&&backlight);
    r=request("on");r.auth=auth;privacy(&r);assert(privacy_dark&&!backlight);
    now+=14000000;r=request("heartbeat");r.auth=auth;privacy(&r);assert(privacy_dark);
    now+=15000000;privacy_update();assert(!privacy_dark&&backlight);
    r=request("heartbeat");r.auth=auth;privacy(&r);assert(!privacy_dark); /* no automatic re-darkening */
    backlight_error=1;r=request("on");r.auth=auth;privacy(&r);assert(!strcmp(r.code,"503 Service Unavailable")&&!privacy_dark);
    backlight_error=0;backlight=false;privacy_update();assert(backlight&&!privacy_uncertain); /* failed write may have reached hardware */
    r=request("off");r.auth=auth;privacy(&r);assert(backlight);
    r=request("on");r.auth=auth;privacy(&r);assert(!backlight);
    backlight_error=1;now+=15000000;privacy_update();assert(privacy_dark);
    backlight_error=0;privacy_update();assert(backlight&&!privacy_dark); /* restore retries */
    r=request("on");r.auth=auth;revoke_on_read=true;privacy(&r);assert(!strcmp(r.code,"401 Unauthorized")&&backlight);
    revoke_on_read=false;status.enabled=true;
    r=request("on");r.auth=auth;privacy(&r);assert(!backlight);
    r=request("off");r.auth=auth;privacy(&r);assert(backlight);
    r=request("on");r.auth=auth;privacy(&r);assert(!backlight);
    r=request("play");r.auth=auth;r.host="192.168.4.1:8080";command(&r);assert(!strcmp(r.code,"202 Accepted")&&actions==1);
    r=request("volume=100");r.auth=auth;command(&r);assert(volume==100);
    r=request("voice_on");r.auth=auth;command(&r);assert(voice==1);
    r=request("voice_off");r.auth=auth;command(&r);assert(voice==0);
    r=request("capture");r.auth=auth;command(&r);assert(captures==1);
    r=request("camera_on");command(&r);assert(!strcmp(r.code,"401 Unauthorized")&&!camera_remote);
    r.auth=auth;command(&r);assert(!strcmp(r.code,"202 Accepted")&&camera_remote);
    r=request("camera_off");r.auth=auth;command(&r);assert(!camera_remote);
    r=request("camera_on");r.auth=auth;command(&r);assert(camera_remote);
    r=request("volume=101");r.auth=auth;command(&r);assert(!strcmp(r.code,"400 Bad Request")&&volume==100);
    accept=false;r=request("next");r.auth=auth;command(&r);assert(!strcmp(r.code,"409 Conflict")&&actions==1);
    r=request("play");r.auth=auth;r.recv_limit=-1;command(&r);assert(!strcmp(r.code,"400 Bad Request"));
    r=request("play");r.auth="Bearer 0123456789abcdef0123456789abcdee";command(&r);assert(!strcmp(r.code,"401 Unauthorized"));
    assert(remote_control_enable(false)==ESP_OK);assert(!status.enabled&&!status.paired&&!token[0]&&!status.pin[0]&&!camera_remote&&backlight&&!privacy_dark);
    r=request("play");r.auth=auth;command(&r);assert(!strcmp(r.code,"401 Unauthorized")&&actions==1);
    uint32_t stale=generation;
    remote_control_enable(true);
    assert(!status.running);
    r=request("000000");r.body="\0\0\0\0\0\0";pair(&r);
    assert(!strcmp(r.code,"409 Conflict")&&!status.paired);
    server_ready(stale,ESP_OK,"0123456789abcdef0123456789abcdef","123456");
    assert(!status.running&&!token[0]);
    server_ready(generation,ESP_OK,"0123456789abcdef0123456789abcdef","123456");
    r=request("123456");pair(&r);assert(status.running&&status.paired);
    assert(!retire_if_idle());
    remote_control_enable(false);server=(void *)1;
    assert(!retire_if_idle()); /* HTTP server must be torn down before worker exit. */
    server=NULL;assert(retire_if_idle()&&!worker);
    create_ok=false;assert(remote_control_enable(true)==ESP_ERR_NO_MEM);
    assert(!status.enabled&&!status.running&&!worker&&status.error==ESP_ERR_NO_MEM);
    create_ok=true;assert(remote_control_enable(true)==ESP_OK&&worker&&status.enabled);
    assert(!retire_if_idle());
    assert(!held);
    server_ready(generation,ESP_OK,"0123456789abcdef0123456789abcdef","123456");
    r=request("123456");pair(&r);assert(status.paired);
    r=request("test-secret");r.uri="/api/plans/opencode_go/key";
    plan_change(&r);assert(!strcmp(r.code,"401 Unauthorized")&&key_submissions==0);
    r.auth=auth;r.host="evil.example";plan_change(&r);assert(!strcmp(r.code,"403 Forbidden"));
    r.host="192.168.43.123:8080";r.uri="/api/plans/unknown/key";plan_change(&r);assert(!strcmp(r.code,"404 Not Found"));
    r.uri="/api/plans/opencode_go/key";plan_change(&r);assert(!strcmp(r.code,"202 Accepted")&&key_submissions==1&&!strcmp(saved_key,"test-secret"));
    r=request("bad key!");r.auth=auth;r.uri="/api/plans/opencode_go/key";plan_change(&r);assert(!strcmp(r.code,"400 Bad Request")&&key_submissions==1);
    r=request("bad-key!");r.body="bad\0key!";r.auth=auth;r.uri="/api/plans/opencode_go/key";plan_change(&r);assert(!strcmp(r.code,"400 Bad Request"));
    char longest[258];memset(longest,'x',257);longest[257]=0;
    r=request(longest);r.auth=auth;r.uri="/api/plans/opencode_go/key";plan_change(&r);assert(!strcmp(r.code,"400 Bad Request"));
    longest[256]=0;r=request(longest);r.auth=auth;r.uri="/api/plans/opencode_go/key";plan_change(&r);assert(!strcmp(r.code,"202 Accepted"));
    r=request("12345678");r.auth=auth;r.uri="/api/plans/opencode_go/key";key_failure=ESP_ERR_NO_MEM;plan_change(&r);assert(!strcmp(r.code,"503 Service Unavailable"));key_failure=0;
    r=request("clear");r.auth=auth;r.uri="/api/plans/opencode_go/clear";plan_change(&r);assert(!strcmp(r.code,"202 Accepted")&&!saved_key[0]);
    r=request("");r.auth=auth;plan_list(&r);assert(!strcmp(r.code,"200 OK"));
    cJSON *json=cJSON_Parse(r.response);assert(json);cJSON_Delete(json);assert(!strstr(r.response,"secret")&&!strstr(r.response,"mask"));
    int accepted=key_submissions;
    r=request("slow-secret");r.auth=auth;r.uri="/api/plans/opencode_go/key";r.recv_limit=-1;
    plan_change(&r);assert(!strcmp(r.code,"408 Request Timeout")&&key_submissions==accepted);
    r=request("late-secret");r.auth=auth;r.uri="/api/plans/opencode_go/key";revoke_on_read=true;plan_change(&r);assert(!strcmp(r.code,"401 Unauthorized")&&key_submissions==accepted);
    puts("PASS actual HTTP handlers: Host/Origin, AP+STA, pairing/lockout, bearer, allowlist, busy, timeout, revoke on off");
}
'''


def main():
    # cJSON source: CJSON_SRC=<dir with cJSON.c> wins, else ESP-IDF's bundled copy.
    cjson_dir = os.environ.get("CJSON_SRC")
    if not cjson_dir:
        if not os.environ.get("IDF_PATH"):
            raise SystemExit("Set IDF_PATH (or CJSON_SRC) so the tests can compile the cJSON source.")
        cjson_dir = Path(os.environ["IDF_PATH"]) / 'components/json/cJSON'
    cjson_dir = Path(cjson_dir)
    with tempfile.TemporaryDirectory(prefix='box3-remote-tests-') as directory:
        work=Path(directory)
        protocol=ROOT/'components/remote_control/src/remote_protocol.c'
        run(work,'protocol',[ROOT/'tests/test_remote_protocol.c',protocol],['components/remote_control/src'])
        source=work/'server.c'; source.write_text(server_source())
        run(work,'server',[source,protocol,cjson_dir/'cJSON.c'],['components/remote_control/src',str(cjson_dir)])
        html=(ROOT/'components/remote_control/web/remote.html').read_text()
        script=work/'remote.js';script.write_text(html.split('<script>')[1].split('</script>')[0])
        subprocess.run(['node','--check',str(script)],check=True)
        subprocess.run(['node',str(ROOT/'tests/test_remote_web.cjs'),str(script)],check=True)

if __name__=='__main__':main()
