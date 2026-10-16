"""Host tests for actual HTTP guard/dispatch functions; no ESP compilation."""
from pathlib import Path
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
#define pdPASS 1
#define portMAX_DELAY 0
typedef struct {bool enabled,running,paired; int error; char address[48],pin[7];} remote_status_t;
static int lock=1,held;
static void *worker=(void *)1, *server;
static remote_status_t status;
static uint32_t generation;
static char token[33];
static unsigned bad_pins;
static int64_t locked_until, now;
static int64_t esp_timer_get_time(void){return now;}
static void xSemaphoreTake(int x,int y){(void)x;(void)y;assert(!held);held=1;}
static void xSemaphoreGive(int x){(void)x;assert(held);held=0;}
static void xTaskNotifyGive(void *x){(void)x;assert(held);}
static bool create_ok=true;
static void remote_worker(void *arg){(void)arg;}
static int xTaskCreate(void (*fn)(void *),const char *name,int size,void *arg,int priority,void **handle)
{(void)fn;(void)name;(void)size;(void)arg;(void)priority;assert(held);if(!create_ok)return 0;*handle=(void *)1;return pdPASS;}
typedef struct {const char *host,*origin,*auth,*body; size_t content_len,offset; int recv_limit; char code[40],response[128];} httpd_req_t;
static size_t httpd_req_get_hdr_value_len(httpd_req_t *r,const char *name){return !strcmp(name,"Origin") && r->origin ? strlen(r->origin):0;}
static int httpd_req_get_hdr_value_str(httpd_req_t *r,const char *name,char *out,size_t cap){const char *v=!strcmp(name,"Host")?r->host:!strcmp(name,"Origin")?r->origin:r->auth;if(!v||strlen(v)>=cap)return -1;strcpy(out,v);return ESP_OK;}
static int httpd_req_recv(httpd_req_t *r,char *out,size_t len){if(r->recv_limit<0)return -1;if(r->recv_limit>0&&len>(size_t)r->recv_limit)len=r->recv_limit;memcpy(out,r->body+r->offset,len);r->offset+=len;return (int)len;}
static void httpd_resp_set_status(httpd_req_t *r,const char *code){snprintf(r->code,sizeof(r->code),"%s",code);}
static void httpd_resp_set_type(httpd_req_t *r,const char *type){(void)r;(void)type;}
static void httpd_resp_set_hdr(httpd_req_t *r,const char *key,const char *value){(void)r;(void)key;(void)value;}
static int httpd_resp_sendstr(httpd_req_t *r,const char *body){snprintf(r->response,sizeof(r->response),"%s",body);return ESP_OK;}
static bool interface_host(const char *key,char *host,size_t cap){snprintf(host,cap,"%s",!strcmp(key,"WIFI_STA_DEF")?"192.168.43.123:8080":"192.168.4.1:8080");return true;}
typedef enum{MEDIA_AUDIO_PLAY,MEDIA_AUDIO_PAUSE,MEDIA_AUDIO_NEXT,MEDIA_AUDIO_PREV} media_audio_action_t;
static int actions,volume,voice,captures; static bool accept=true;
static bool media_audio_control(media_audio_action_t a){(void)a;assert(held);if(accept)++actions;return accept;}
static void media_audio_set_volume(int v){assert(held);volume=v;}
static int voice_control_enable(bool v){assert(held);voice=v;return ESP_OK;}
static int media_camera_capture(void){assert(held);++captures;return accept?ESP_OK:1;}
'''
    for name in ['host_allowed','reply','authorized','body_read','pair','command','server_ready','retire_if_idle','remote_control_enable']:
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
    r=request("play");r.auth=auth;r.host="192.168.4.1:8080";command(&r);assert(!strcmp(r.code,"202 Accepted")&&actions==1);
    r=request("volume=100");r.auth=auth;command(&r);assert(volume==100);
    r=request("voice_on");r.auth=auth;command(&r);assert(voice==1);
    r=request("voice_off");r.auth=auth;command(&r);assert(voice==0);
    r=request("capture");r.auth=auth;command(&r);assert(captures==1);
    r=request("volume=101");r.auth=auth;command(&r);assert(!strcmp(r.code,"400 Bad Request")&&volume==100);
    accept=false;r=request("next");r.auth=auth;command(&r);assert(!strcmp(r.code,"409 Conflict")&&actions==1);
    r=request("play");r.auth=auth;r.recv_limit=-1;command(&r);assert(!strcmp(r.code,"400 Bad Request"));
    r=request("play");r.auth="Bearer 0123456789abcdef0123456789abcdee";command(&r);assert(!strcmp(r.code,"401 Unauthorized"));
    assert(remote_control_enable(false)==ESP_OK);assert(!status.enabled&&!status.paired&&!token[0]&&!status.pin[0]);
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
    puts("PASS actual HTTP handlers: Host/Origin, AP+STA, pairing/lockout, bearer, allowlist, busy, timeout, revoke on off");
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='box3-remote-tests-') as directory:
        work=Path(directory)
        protocol=ROOT/'components/remote_control/src/remote_protocol.c'
        run(work,'protocol',[ROOT/'tests/test_remote_protocol.c',protocol],['components/remote_control/src'])
        source=work/'server.c'; source.write_text(server_source())
        run(work,'server',[source,protocol],['components/remote_control/src'])
        html=(ROOT/'components/remote_control/web/remote.html').read_text()
        script=work/'remote.js';script.write_text(html.split('<script>')[1].split('</script>')[0])
        subprocess.run(['node','--check',str(script)],check=True)
        subprocess.run(['node',str(ROOT/'tests/test_remote_web.cjs'),str(script)],check=True)

if __name__=='__main__':main()
