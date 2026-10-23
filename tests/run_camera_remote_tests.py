"""Host checks for the production camera lifecycle and authenticated frame handler."""
from pathlib import Path
import subprocess
import tempfile
from run_voice_tests import ROOT, function


def main():
    source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
typedef int esp_err_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
static int64_t now;
static int64_t esp_timer_get_time(void){return now;}
static bool ready=true;
static bool media_ready(void){return ready;}
static int halted,opened,closed,saved;
static void media_view_halt(void){++halted;}
enum {CAMERA_STATE_CLOSED,CAMERA_STATE_STREAMING};
static int state;
static int camera_state(void){return state;}
static int camera_open(void){++opened;state=CAMERA_STATE_STREAMING;return ESP_OK;}
static void camera_close(void){++closed;state=CAMERA_STATE_CLOSED;}
typedef struct {int unused;} camera_still_t;
typedef struct {uint32_t seq;bool busy;esp_err_t error;int count;} media_camera_info_t;
static int camera_capture_still(camera_still_t *s,int timeout){(void)s;(void)timeout;return ESP_OK;}
static void camera_still_free(camera_still_t *s){(void)s;}
static int media_capture_save(camera_still_t *s,char *p,size_t n){(void)s;(void)p;(void)n;++saved;return ESP_OK;}
static int media_capture_count(void){return saved;}
void media_capture_catalog_changed(const char *p){(void)p;}
'''
    production = (ROOT/'components/media/src/camera_control.c').read_text()
    source += '\n'.join(line for line in production.splitlines() if not line.startswith('#include'))
    source += r'''
int main(void){
 media_camera_control_init();
 assert(!media_camera_remote_refresh());
 ready=false;assert(media_camera_remote(true)==ESP_ERR_INVALID_STATE);
 assert(!media_camera_remote_refresh());ready=true;
 assert(media_camera_remote(true)==ESP_OK&&halted==1);
 media_camera_control_poll(false);assert(opened==1); /* No SD needed for preview. */
 now=14000000;assert(media_camera_remote_refresh());
 now=16000000;media_camera_control_poll(false);assert(closed==0);
 assert(media_camera_capture()==ESP_OK);media_camera_control_poll(true);
 assert(saved==1&&!s_info.busy&&s_info.seq==1);
 now=29000000;assert(!media_camera_remote_refresh());
 assert(media_camera_capture()==ESP_ERR_INVALID_STATE);
 media_camera_control_poll(false);assert(closed==1);
 assert(media_camera_remote(true)==ESP_OK);media_camera_control_poll(false);
 assert(opened==2);assert(media_camera_remote(false)==ESP_OK);
 assert(!media_camera_remote_refresh());media_camera_control_poll(false);assert(closed==2);
 media_camera_visible(true);media_camera_control_poll(false);assert(opened==3);
 assert(media_camera_remote(true)==ESP_OK);assert(media_camera_remote(false)==ESP_OK);
 media_camera_control_poll(false);assert(closed==2); /* Local page keeps ownership. */
 media_camera_visible(false);media_camera_control_poll(false);assert(closed==3);
 puts("PASS remote camera: startup, media unavailable, refresh, expiry, explicit stop, SD-independent preview, capture, local page ownership");
}
'''
    preview = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define CAMERA_FRAME_W 320
#define CAMERA_FRAME_H 240
#define portMAX_DELAY 0
static int lock,held;
static void xSemaphoreTake(int l,int t){(void)l;(void)t;assert(!held);held=1;}
static void xSemaphoreGive(int l){(void)l;held=0;}
typedef struct {char status[40];} httpd_req_t;
typedef struct {bool is_jpeg;int width,height;size_t len;char *data;} camera_still_t;
static bool host=true,auth=true,active=true,revoke=false,format=true;
static int captured,freed,sent,refreshed;
static bool host_allowed(httpd_req_t *r){(void)r;return host;}
static bool authorized(httpd_req_t *r){(void)r;assert(held);return auth;}
static bool paired_request(httpd_req_t *r){(void)r;return auth;}
static bool media_camera_remote_refresh(void){assert(held);++refreshed;return active;}
static int reply(httpd_req_t *r,const char *s,const char *body){(void)body;snprintf(r->status,sizeof(r->status),"%s",s);return 0;}
static int camera_capture_still(camera_still_t *s,int t){(void)t;++captured;*s=(camera_still_t){.width=320,.height=240,.len=format?320*240*2:1};if(revoke)auth=false;return 0;}
static void camera_still_free(camera_still_t *s){(void)s;++freed;}
static void httpd_resp_set_type(httpd_req_t *r,const char *t){(void)r;(void)t;}
static void httpd_resp_set_hdr(httpd_req_t *r,const char *n,const char *v){(void)r;(void)n;(void)v;}
static int httpd_resp_send(httpd_req_t *r,const char *d,size_t n){(void)r;(void)d;assert(n==320*240*2);++sent;return 0;}
'''
    preview += function('components/remote_control/src/remote_control.c', 'camera_preview')
    preview += r'''
int main(void){
 httpd_req_t r={0};host=false;camera_preview(&r);assert(!strcmp(r.status,"403 Forbidden")&&!captured&&!refreshed);
 host=true;auth=false;camera_preview(&r);assert(!strcmp(r.status,"401 Unauthorized")&&!captured&&!refreshed);
 auth=true;active=false;camera_preview(&r);assert(!strcmp(r.status,"410 Gone")&&!captured);
 active=true;camera_preview(&r);assert(captured==1&&freed==1&&sent==1);
 format=false;camera_preview(&r);assert(!strcmp(r.status,"503 Service Unavailable")&&freed==2&&sent==1);
 format=true;revoke=true;camera_preview(&r);assert(!strcmp(r.status,"401 Unauthorized")&&freed==3&&sent==1);
 assert(!held);puts("PASS camera HTTP: Host, pairing, inactive lease, frame size, release, revoke before send");
}
'''
    with tempfile.TemporaryDirectory() as directory:
        for name, text in [('lifecycle',source), ('preview',preview)]:
            path = Path(directory)/f'{name}.c'
            path.write_text(text)
            binary = Path(directory)/name
            subprocess.run(['cc','-std=c17','-Wall','-Wextra','-Werror',str(path),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True)


if __name__ == '__main__':
    main()
