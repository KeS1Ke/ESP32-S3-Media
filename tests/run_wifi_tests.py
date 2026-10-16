"""Host-only tests of production Wi-Fi queue and deferred persistence helpers."""
from pathlib import Path
import tempfile
import subprocess
from run_voice_tests import ROOT, function, run


def queue_source():
    source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_NO_MEM 3
#define LOCK() ((void)0)
#define UNLOCK() ((void)0)
static jmp_buf finished;
#define pdPASS 1
static void *s_worker;
static bool create_ok=true;
static void control_task(void *arg);
static int xTaskCreate(void (*fn)(void *),const char *name,int size,void *arg,int priority,void **handle)
{(void)fn;(void)name;(void)size;(void)arg;(void)priority;if(!create_ok)return 0;*handle=(void *)1;return pdPASS;}
static void vTaskDelete(void *task){(void)task;longjmp(finished,1);}
'''
    header = (ROOT/'components/wifi/include/wifi.h').read_text()
    a=header.index('typedef enum { WIFI_CMD_ENABLE'); b=header.index('wifi_command_t;',a)+len('wifi_command_t;')
    source += header[a:b]
    code=(ROOT/'components/wifi/src/wifi_control.c').read_text()
    a=code.index('typedef struct { wifi_command_t');b=code.index('static esp_err_t enqueue',a)
    source+=code[a:b]
    source+=r'''
static int calls, reject; static char got_ssid[33], got_pass[65];
static void wifi_secure_zero(void *p,size_t n){memset(p,0,n);}
static int wifi_set_enabled(bool on){++calls;return on?ESP_OK:reject;}
static int wifi_prov_start(void){++calls;return ESP_OK;}
static int wifi_prov_stop(void){return ESP_OK;}
static int wifi_forget(void){++calls;return ESP_OK;}
static int wifi_prov_new_session(void){++calls;return ESP_OK;}
static int wifi_scan_start(void){++calls;return reject;}
static int wifi_connect(const char *ssid,const char *pass,bool save){assert(save);++calls;strcpy(got_ssid,ssid);strcpy(got_pass,pass);return reject;}
'''
    for name in ['enqueue','wifi_request','wifi_request_connect','wifi_request_status','control_task']:
        source+='\n'+function('components/wifi/src/wifi_control.c',name)
    return source+r'''
static void drain(void){if(!setjmp(finished))control_task(NULL);}
int main(void){
    assert(wifi_request(WIFI_CMD_SCAN)==ESP_ERR_INVALID_STATE);
    s_ready=true;
    create_ok=false;assert(wifi_request(WIFI_CMD_SCAN)==ESP_ERR_NO_MEM&&s_count==0&&!s_worker);
    create_ok=true;
    assert(wifi_request(WIFI_CMD_CONNECT)==ESP_ERR_INVALID_ARG);
    assert(wifi_request_connect("","")==ESP_ERR_INVALID_ARG);
    assert(wifi_request_connect("test","short")==ESP_ERR_INVALID_ARG);
    char long_ssid[34];memset(long_ssid,'s',33);long_ssid[33]=0;
    assert(wifi_request_connect(long_ssid,"")==ESP_ERR_INVALID_ARG);
    char long_pass[65];memset(long_pass,'p',64);long_pass[64]=0;
    assert(wifi_request_connect("test",long_pass)==ESP_ERR_INVALID_ARG);
    char ssid[]="Phone hotspot",pass[]="password";
    assert(wifi_request_connect(ssid,pass)==ESP_OK);
    memset(pass,'x',8);memset(ssid,'x',13); /* Queue owns its copy. */
    drain();assert(calls==1&&!strcmp(got_ssid,"Phone hotspot")&&!strcmp(got_pass,"password"));
    request_t empty={0};assert(!memcmp(&s_queue[0],&empty,sizeof(empty)));
    assert(wifi_request_connect("open","")==ESP_OK);drain();assert(!got_pass[0]);
    for(int i=0;i<8;++i)assert(wifi_request(WIFI_CMD_SCAN)==ESP_OK);
    assert(wifi_request_connect("test","password")==ESP_ERR_NO_MEM);
    reject=123;drain();
    uint32_t seq;wifi_command_t command;esp_err_t error;
    wifi_request_status(&seq,&command,&error);
    assert(seq==10&&command==WIFI_CMD_SCAN&&error==123);
    assert(calls==10&&s_count==0&&!s_worker);
    puts("PASS Wi-Fi queue: validation, copied credentials, wiping, FIFO capacity, async errors");
}
'''


def persistence_source():
    source=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_INVALID_ARG 2
#define WIFI_SSID_MAX 32
#define WIFI_PASS_MAX 64
#define ESP_LOGW(...) ((void)0)
#define taskENTER_CRITICAL(x) ((void)(x))
#define taskEXIT_CRITICAL(x) ((void)(x))
typedef enum {WIFI_ST_OFF,WIFI_ST_IDLE,WIFI_ST_SCANNING,WIFI_ST_CONNECTING,WIFI_ST_CONNECTED,WIFI_ST_FAILED} wifi_state_t;
static bool s_inited=true,s_enabled=true,s_started=true,s_have_target,s_save_on_ip,s_ignore_disc,s_ever_up;
static char s_ssid[33],s_pass[65];static int s_retry_tmr,s_rssi_tmr;
static int saved,started,saved_error;static char stored_ssid[33]="old",stored_pass[65]="old-password";
static void lock(void){}static void unlock(void){}
static void esp_timer_stop(int t){(void)t;}
static wifi_state_t state=WIFI_ST_IDLE;
static wifi_state_t st_get(void){return state;}
static int s_mux,scan_result;
static uint32_t s_scan_seq;
static bool s_scan_busy;
static esp_err_t s_scan_error;
static int wifi_scan_kick(void){return scan_result;}
static void st_set(wifi_state_t st,const char *ssid,int rssi,int ip){(void)ssid;(void)rssi;(void)ip;state=st;}
static void clear_target_locked(void){s_have_target=false;s_save_on_ip=false;s_ever_up=false;memset(s_pass,0,sizeof(s_pass));s_ssid[0]=0;}
static void strlcpy(char *d,const char *s,size_t n){snprintf(d,n,"%s",s);}
static int esp_wifi_disconnect(void){return ESP_OK;}
static int do_connect_locked(void){++started;return ESP_OK;}
static int wifi_set_enabled(bool on){s_enabled=on;return ESP_OK;}
static int wifi_store_save(const char *ssid,const char *pass){++saved;if(saved_error)return saved_error;strcpy(stored_ssid,ssid);strcpy(stored_pass,pass);return ESP_OK;}
'''
    for name in ['wifi_connect','save_connected_target','wifi_scan_start','wifi_scan_status']:
        source+='\n'+function('components/wifi/src/wifi.c',name)
    return source+r'''
int main(void){
 assert(wifi_connect("new","password",true)==ESP_OK);
 assert(started==1&&saved==0&&!strcmp(stored_ssid,"old"));
 /* Authentication failure: no GOT_IP, so the stored working credentials survive. */
 clear_target_locked();assert(!strcmp(stored_pass,"old-password"));
 assert(wifi_connect("new","password",true)==ESP_OK);
 assert(save_connected_target()==ESP_OK&&saved==1&&!strcmp(stored_ssid,"new"));
 assert(save_connected_target()==ESP_OK&&saved==1); /* DHCP refresh must not rewrite flash. */
 assert(wifi_connect("third","password",true)==ESP_OK);saved_error=123;
 assert(save_connected_target()==123&&saved==2&&!strcmp(stored_ssid,"new"));
 state=WIFI_ST_CONNECTED;
 assert(wifi_scan_start()==ESP_OK&&state==WIFI_ST_CONNECTED&&s_scan_busy);
 assert(wifi_scan_start()==ESP_ERR_INVALID_STATE);
 s_scan_busy=false;scan_result=123;state=WIFI_ST_IDLE;
 assert(wifi_scan_start()==123&&state==WIFI_ST_IDLE&&!s_scan_busy);
 uint32_t seq;bool busy;esp_err_t error;wifi_scan_status(&seq,&busy,&error);
 assert(seq==1&&!busy&&error==123);
 s_enabled=false;assert(wifi_scan_start()==ESP_ERR_INVALID_STATE);
 s_enabled=true;state=WIFI_ST_CONNECTING;scan_result=ESP_OK;
 assert(wifi_scan_start()==ESP_OK&&!s_have_target&&state==WIFI_ST_SCANNING);
 puts("PASS Wi-Fi scan: connected state preserved, busy/error/off, cancel reconnect for explicit scan");
 puts("PASS Wi-Fi persistence: failed attempt preserves saved network, save on success, no duplicate writes, save error");
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='box3-wifi-tests-') as directory:
        work=Path(directory)
        html=(ROOT/'components/wifi/web/portal.html').read_text()
        script=work/'portal.js';script.write_text(html.split('<script>')[1].split('</script>')[0])
        subprocess.run(['node','--check',str(script)],check=True)
        for name,source in [('queue',queue_source()),('persistence',persistence_source())]:
            file=work/(name+'.c');file.write_text(source);run(work,name,[file])

if __name__=='__main__':main()
