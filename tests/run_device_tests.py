"""Host regressions for the phone device mailbox, LVGL dispatch and HTTP boundary."""
import os
from pathlib import Path
import subprocess
import tempfile
from run_voice_tests import ROOT, function

STUB = '''#pragma once
#define portMUX_TYPE int
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
'''
PREFIX = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "remote_device.h"
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NO_MEM 0x101
#define portMAX_DELAY 0
typedef int esp_err_t;
static void plan_monitor_secure_zero(void *p,size_t n){volatile unsigned char *s=p;while(n--)*s++=0;}
'''
UI = r'''
typedef enum {PAGE_MENU,PAGE_HOME,PAGE_GALLERY,PAGE_AUDIO,PAGE_SETTINGS,PAGE_CAMERA,PAGE_WIFI,PAGE_PLANS,PAGE_USAGE,PAGE_VIDEO,PAGE_MODULES,PAGE_WEATHER} ui_page_t;
#define SETTINGS_MODULE_SETTING 1u
#define SETTINGS_MODULE_GALLERY 2u
#define SETTINGS_MODULE_VIDEO 4u
#define SETTINGS_MODULE_AUDIO 8u
#define SETTINGS_MODULE_CAMERA 16u
#define SETTINGS_MODULE_PLANS 32u
#define SETTINGS_MODULE_ON(mask,module) (((mask)&(module))!=0)
static uint32_t ui_modules=63,ui_active_modules=63;
static bool ui_auto_rotate,ui_accent_cyan,ui_gallery_zoom,ui_rebuild_requested;
static ui_page_t ui_page;
static bool ready=true,sd=true,delete_ok=true;
static int steps,plays,saves,restarts,save_error,flags,network_command,network_result,refreshes;
static char selected_target[288]="/sdcard/PICTURE/test.jpg",connected_ssid[33],connected_password[65];
static void ui_go_back(void){ui_page=PAGE_MENU;}
static bool media_ready(void){return ready;}
static bool media_sd_ready(void){return sd;}
static bool media_view_delete_target(const char *p){return delete_ok&&!strcmp(p,selected_target);}
static void media_view_delete_target_copy(char *p,size_t n){snprintf(p,n,"%s",selected_target);}
static void ui_gallery_apply_scale(void){}
static void media_view_step(int delta){steps+=delta;}
typedef struct {int index,count,frame_id,progress;bool playing,paused;char name[64],detail[72];} media_view_info_t;
static media_view_info_t view={.count=2,.playing=true};
static void media_view_info(media_view_info_t *out){*out=view;}
static bool media_video_control(bool play){if(view.paused==play)++plays;view.paused=!play;return true;}
static void ui_camera_toggle_mirror(void){flags^=1;}
static void ui_camera_toggle_flip(void){flags^=2;}
static void ui_camera_toggle_rotate(void){flags^=4;}
static void ui_camera_cycle_fit(void){flags^=8;}
static void ui_camera_toggle_review(void){flags^=16;}
static unsigned ui_camera_remote_flags(void){return flags;}
typedef struct {bool auto_rotate,accent_cyan;uint32_t modules;} settings_t;
static int settings_store_save_now(const settings_t *s){(void)s;++saves;return save_error;}
static void esp_restart(void){++restarts;}
enum {WIFI_CMD_SCAN,WIFI_CMD_FORGET,WIFI_CMD_DISABLE,WIFI_CMD_ENABLE};
static int wifi_request(int command){network_command=command;return network_result;}
static int wifi_request_connect(const char *ssid,const char *pass){strcpy(connected_ssid,ssid);strcpy(connected_password,pass);return network_result;}
static int plan_monitor_refresh(void){++refreshes;return 0;}
static int remote_control_enable(bool enabled){assert(!enabled);remote_device_cancel();return 0;}
static int64_t esp_timer_get_time(void){return 1000000;}
'''
UI_MAIN = r'''
static void execute(remote_device_action_t action,int value,int expected){
 remote_device_request_t r={.action=action,.value=value};uint32_t seq;
 assert(remote_device_submit(&r,&seq));ui_remote_tick();
 remote_device_state_t s;remote_device_snapshot(&s);assert(!s.busy&&s.sequence==seq&&s.error==expected);
}
int main(void){
 remote_device_request_t r={.action=DEVICE_MENU};uint32_t seq;
 assert(!remote_device_submit(&r,&seq));ui_remote_tick();
 assert(remote_device_submit(&r,&seq));assert(!remote_device_submit(&r,&seq));
 remote_device_request_t got;assert(remote_device_take(&got));assert(!remote_device_take(&got));
 assert(!remote_device_submit(&r,&seq));remote_device_complete(0);
 assert(remote_device_submit(&r,&seq));remote_device_cancel();assert(!remote_device_take(&got));
 assert(remote_device_parse("module_mask",63)==DEVICE_MODULE_MASK);
 assert(remote_device_parse("module_mask",64)==DEVICE_NONE);
 assert(remote_device_parse("auto_rotate",2)==DEVICE_NONE);
 assert(remote_device_parse("restart",1)==DEVICE_NONE);
 assert(remote_device_parse("video_play",-1)==DEVICE_NONE);
 assert(remote_device_parse("delete",0)==DEVICE_NONE);
 assert(remote_device_parse(NULL,0)==DEVICE_NONE);
 ui_active_modules=0;execute(DEVICE_GALLERY,0,ESP_ERR_INVALID_STATE);assert(ui_page==PAGE_MENU);
 execute(DEVICE_MODULES,0,0);assert(ui_page==PAGE_MODULES);ui_active_modules=63;
 execute(DEVICE_GALLERY_NEXT,0,ESP_ERR_INVALID_STATE);assert(!steps);
 execute(DEVICE_WEATHER,0,0);assert(ui_page==PAGE_WEATHER);
 execute(DEVICE_GALLERY,0,0);assert(ui_page==PAGE_GALLERY);
 execute(DEVICE_GALLERY_NEXT,0,0);assert(steps==1);
 execute(DEVICE_GALLERY_ZOOM,1,0);assert(ui_gallery_zoom);
 r.action=DEVICE_GALLERY_DELETE;strcpy(r.target,"/sdcard/PICTURE/old.jpg");
 assert(remote_device_submit(&r,&seq));ui_remote_tick();remote_device_state_t state;remote_device_snapshot(&state);assert(state.error==ESP_ERR_INVALID_STATE);
 strcpy(r.target,selected_target);assert(remote_device_submit(&r,&seq));ui_remote_tick();remote_device_snapshot(&state);assert(!state.error);
 execute(DEVICE_VIDEO,0,0);execute(DEVICE_VIDEO_PAUSE,0,0);assert(plays==1&&view.paused);
 execute(DEVICE_VIDEO_PAUSE,0,0);assert(plays==1);execute(DEVICE_VIDEO_PLAY,0,0);assert(plays==2&&!view.paused);
 save_error=ESP_ERR_NO_MEM;execute(DEVICE_AUTO_ROTATE,1,ESP_ERR_NO_MEM);assert(!ui_auto_rotate);
 save_error=0;execute(DEVICE_AUTO_ROTATE,1,0);assert(ui_auto_rotate);
 execute(DEVICE_MODULE_MASK,0,0);assert(ui_modules==0&&ui_active_modules==63);
 execute(DEVICE_RESTART,0,0);assert(restarts==1);
 execute(DEVICE_CAMERA_MIRROR,0,0);assert(flags==1);
 execute(DEVICE_CAMERA_FIT,0,ESP_ERR_INVALID_STATE);
 execute(DEVICE_CAMERA,0,0);execute(DEVICE_CAMERA_FIT,0,0);assert(flags==9);
 r=(remote_device_request_t){.action=DEVICE_WIFI_CONNECT};strcpy(r.ssid,"Home");strcpy(r.password,"test-password");
 assert(remote_device_submit(&r,&seq));ui_remote_tick();assert(!strcmp(connected_ssid,"Home")&&!strcmp(connected_password,"test-password"));
 execute(DEVICE_WIFI_OFF,0,0);assert(network_command==WIFI_CMD_DISABLE);
 execute(DEVICE_PLANS_REFRESH,0,0);assert(refreshes==1);
 execute(DEVICE_REMOTE_OFF,0,0);
 puts("PASS device mailbox/dispatch: serialization, cancellation, disabled modules, page guards, exact delete target, video idempotence, settings rollback, restart, Wi-Fi and camera");
}
'''
HTTP = r'''
#include <math.h>
#include "cJSON.h"
typedef struct {const char *body;size_t content_len;char status[40],response[128];} httpd_req_t;
static bool host=true,auth=true,revoke=false;
static int lock,held,read_error;
static void xSemaphoreTake(int l,int t){(void)l;(void)t;assert(!held);held=1;}
static void xSemaphoreGive(int l){(void)l;held=0;}
static bool host_allowed(httpd_req_t *r){(void)r;return host;}
static bool paired_request(httpd_req_t *r){(void)r;return auth;}
static bool authorized(httpd_req_t *r){(void)r;assert(held);return auth;}
static int reply(httpd_req_t *r,const char *status,const char *body){snprintf(r->status,sizeof(r->status),"%s",status);snprintf(r->response,sizeof(r->response),"%s",body);return 0;}
static int body_read(httpd_req_t *r,char *out,size_t cap){if(read_error)return read_error;if(r->content_len>=cap)return ESP_ERR_INVALID_SIZE;memcpy(out,r->body,r->content_len);out[r->content_len]=0;if(revoke)auth=false;return 0;}
'''
HTTP_MAIN = r'''
static void call(const char *body,const char *expected){httpd_req_t r={.body=body,.content_len=strlen(body)};device_command(&r);assert(!strcmp(r.status,expected));}
int main(void){
 remote_device_state_t s={.ready=true};remote_device_publish(&s);
 host=false;call("{}","403 Forbidden");host=true;auth=false;call("{}","401 Unauthorized");auth=true;
 const char *invalid[]={"{}","{\"action\":\"unknown\"}","{\"action\":\"restart\"}","{\"action\":\"module_mask\",\"value\":64,\"confirm\":true}","{\"action\":\"accent\",\"value\":0.5}","{\"action\":\"menu\"}x","{\"action\":\"wifi_connect\",\"confirm\":true}","{\"action\":\"gallery_delete\",\"confirm\":true}","{\"action\":\"wifi_off\",\"confirm\":false}"};
 for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);++i)call(invalid[i],"400 Bad Request");
 call("{\"action\":\"menu\"}","202 Accepted");call("{\"action\":\"menu\"}","409 Conflict");
 remote_device_request_t r;assert(remote_device_take(&r)&&r.action==DEVICE_MENU);remote_device_complete(0);
 call("{\"action\":\"wifi_connect\",\"ssid\":\"Home\",\"password\":\"test-password\",\"confirm\":true}","202 Accepted");
 assert(remote_device_take(&r)&&!strcmp(r.password,"test-password")&&!strcmp(r.ssid,"Home"));remote_device_complete(0);
 call("{\"action\":\"gallery_delete\",\"target\":\"/sdcard/PICTURE/a.jpg\",\"confirm\":true}","202 Accepted");
 assert(remote_device_take(&r)&&!strcmp(r.target,"/sdcard/PICTURE/a.jpg"));remote_device_complete(0);
 read_error=ESP_ERR_TIMEOUT;call("{}","408 Request Timeout");read_error=0;
 revoke=true;call("{\"action\":\"menu\"}","401 Unauthorized");assert(!remote_device_take(&r));
 puts("PASS device HTTP: authentication, commit-time revocation, strict JSON, value limits, confirmation, busy, timeout and credential handoff");
}
'''

def main():
    cjson=Path(os.environ.get('CJSON_SRC','/workspace/scratch/cJSON'))
    with tempfile.TemporaryDirectory() as directory:
        work=Path(directory);(work/'freertos').mkdir();(work/'freertos/FreeRTOS.h').write_text(STUB)
        production=(ROOT/'components/ui/src/ui_remote.c').read_text()
        ui=PREFIX+UI+'\n'.join(line for line in production.splitlines() if not line.startswith('#include'))+UI_MAIN
        http=PREFIX+HTTP+function('components/remote_control/src/remote_control.c','device_command')+HTTP_MAIN
        for name,source in [('device-ui',ui),('device-http',http)]:
            path=work/(name+'.c');path.write_text(source);binary=work/name
            sources=[path,ROOT/'components/remote_control/src/device_protocol.c',ROOT/'components/remote_control/src/device_mailbox.c']
            if name=='device-http':sources.append(cjson/'cJSON.c')
            subprocess.run(['cc','-std=c17','-Wall','-Wextra','-Werror','-I'+str(work),'-I'+str(ROOT/'components/remote_control/include'),'-I'+str(cjson),*map(str,sources),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True)

if __name__=='__main__':main()
