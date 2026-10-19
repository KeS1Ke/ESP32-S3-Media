"""Host regressions for ownership-driven cleanup; uses production functions."""
from pathlib import Path
import tempfile
import subprocess
from run_voice_tests import function, run, ROOT


def gallery_source():
    s=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define MEDIA_MAX_W 320
#define MEDIA_MAX_H 240
static int command_mux,frame_mux;
static int view_armed,video_active,ui_bound_frame=-1,frame_w,frame_h,decoded_serial;
static uint16_t *frames[2],*prefetch_buf;
static char view_detail[64];
static int live,attempt,fail_at,cleaned;
static int64_t now;
static int64_t esp_timer_get_time(void){return now;}
static void *heap_caps_malloc(size_t n,int caps){(void)caps;if(++attempt==fail_at)return NULL;void *p=malloc(n);assert(p);++live;return p;}
static void heap_caps_free(void *p){if(p){--live;free(p);}}
static void forget_frames(void){++cleaned;}
static void image_release_resources(void){++cleaned;}
static void text_release_resources(void){++cleaned;}
'''
    for name in ['release_gallery_if_idle','prepare_gallery_resources']:
        s+='\n'+function('components/media/src/media.c',name)
    return s+r'''
int main(void){
 prepare_gallery_resources();assert(live==0);
 view_armed=1;fail_at=2;prepare_gallery_resources();assert(live==0&&!frames[0]&&!frames[1]);
 now=2000001;fail_at=attempt+3;prepare_gallery_resources();assert(live==2&&frames[0]&&frames[1]&&!prefetch_buf);
 release_gallery_if_idle();assert(live==2); /* Live page retains both frames. */
 view_armed=0;video_active=1;release_gallery_if_idle();assert(live==2);
 video_active=0;ui_bound_frame=7;release_gallery_if_idle();assert(live==2); /* LVGL still reading. */
 ui_bound_frame=-1;release_gallery_if_idle();assert(live==0&&!frames[0]&&!frames[1]&&decoded_serial==-1);
 int count=cleaned;release_gallery_if_idle();assert(cleaned==count); /* Idempotent. */
 view_armed=1;fail_at=0;prepare_gallery_resources();assert(live==3);
 view_armed=0;release_gallery_if_idle();assert(live==0);
 puts("PASS Gallery ownership: partial OOM rollback, optional prefetch, active/video/UI leases, release/reopen");
}
'''


def settings_source():
    s=r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <setjmp.h>
typedef int esp_err_t;
typedef struct {bool auto_rotate,accent_cyan;} settings_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_NO_MEM 3
#define pdPASS 1
#define LOCK() do{assert(!held);held=1;}while(0)
#define UNLOCK() do{assert(held);held=0;}while(0)
static int held,saves;static void *s_worker;static bool s_ready=true,s_dirty,create_ok=true;
static settings_t s_pending,saved;static jmp_buf finished;
static void store_task(void *arg);
static int xTaskCreate(void (*fn)(void *),const char *name,int size,void *arg,int priority,void **handle)
{(void)fn;(void)name;(void)size;(void)arg;(void)priority;assert(held);if(!create_ok)return 0;*handle=(void *)1;return pdPASS;}
static void vTaskDelete(void *task){(void)task;assert(!held);longjmp(finished,1);}
static int settings_store_save(const settings_t *s){assert(!held);saved=*s;++saves;return ESP_OK;}
'''
    for name in ['settings_store_request_save','store_task']:
        s+='\n'+function('components/settings_store/src/settings_control.c',name)
    return s+r'''
static void drain(void){if(!setjmp(finished))store_task(NULL);}
int main(void){
 settings_t a={true,false},b={false,true};
 create_ok=false;assert(settings_store_request_save(&a)==ESP_ERR_NO_MEM&&!s_dirty&&!s_worker);
 create_ok=true;assert(settings_store_request_save(&a)==ESP_OK);assert(settings_store_request_save(&b)==ESP_OK);
 drain();assert(saves==1&&!saved.auto_rotate&&saved.accent_cyan&&!s_worker&&!s_dirty);
 assert(settings_store_request_save(&a)==ESP_OK);drain();assert(saves==2&&saved.auto_rotate&&!s_worker);
 puts("PASS settings worker: allocation failure, latest snapshot, idle retirement and restart");
}
'''


def plan_source():
    s=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <setjmp.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_NO_MEM 2
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define USAGE_REFRESH_MS (15u*60u*1000u)
#define USAGE_API_KEY_MAX 256
#define PLAN_ID_OPENCODE_GO "opencode_go"
#define OPENCODE_GO_HTTP 1
#define OPENCODE_GO_NO_KEY 2
#define OPENCODE_GO_OK 0
#define WIFI_ST_CONNECTED 1
#define LOCK() do{assert(!held);held=1;}while(0)
#define UNLOCK() do{assert(held);held=0;}while(0)
typedef uint32_t TickType_t;
typedef void *TimerHandle_t;
typedef struct {int value;} usage_snapshot_t;
typedef struct {usage_snapshot_t snapshot;bool has_key,has_snapshot,busy,key_pending;int key_error,result;uint32_t seq;int64_t fetched_unix;char key_mask[17];} plan_monitor_info_t;
typedef struct {int state;} wifi_status_t;
static int held,s_command,fetches,created;static unsigned s_generation;static void *s_worker;
static char s_key[257],stored[257];static bool s_ready=true,create_ok=true,replace_in_fetch;
static plan_monitor_info_t s_info;static TickType_t s_next_refresh,now;
static jmp_buf finished;
enum { CMD_NONE,CMD_REFRESH,CMD_SET,CMD_CLEAR };
static void plan_task(void *arg);
static esp_err_t request(int command,const char *key,size_t length);
static int xTaskCreate(void (*fn)(void *),const char *name,int size,void *arg,int priority,void **handle)
{(void)fn;(void)name;(void)arg;(void)priority;assert(size==16384&&held);if(!create_ok)return 0;*handle=(void *)1;++created;return pdPASS;}
static void vTaskDelete(void *task){(void)task;assert(!held);longjmp(finished,1);}
static TickType_t xTaskGetTickCount(void){return now;}
static void vTaskDelay(TickType_t ticks){(void)ticks;}
static void plan_monitor_secure_zero(void *p,size_t n){memset(p,0,n);}
static void opencode_go_abort_fetch(void){}
static void opencode_go_fetch_begin(void){}
static void usage_store_mask_key(const char *key,char *out,size_t cap){(void)key;snprintf(out,cap,"masked");}
static int store_error;
static int usage_store_set_key(const char *id,const char *key,size_t len){(void)id;if(store_error)return store_error;memcpy(stored,key,len+1);return ESP_OK;}
static int usage_store_clear_key(const char *id){(void)id;stored[0]=0;return ESP_OK;}
static int usage_store_get_key(const char *id,char *key,size_t cap){(void)id;snprintf(key,cap,"%s",stored);return stored[0]?ESP_OK:1;}
static int usage_store_clear_cache(const char *id){(void)id;return ESP_OK;}
static int usage_store_save_cache(const char *id,const usage_snapshot_t *s,int64_t time){(void)id;(void)s;(void)time;return ESP_OK;}
static void wifi_get_status(wifi_status_t *s){s->state=WIFI_ST_CONNECTED;}
static void fetch(plan_monitor_info_t *info,char *key){(void)key;++fetches;assert(!held);info->result=OPENCODE_GO_OK;info->has_snapshot=true;
 if(replace_in_fetch){replace_in_fetch=false;assert(request(CMD_CLEAR,NULL,0)==ESP_OK);}}
'''
    for name in ['arm_usage_refresh','request','plan_task','refresh_timer']:
        s+='\n'+function('components/plan_monitor/src/plan_control.c',name)
    return s+r'''
static void drain(void){if(!setjmp(finished))plan_task(NULL);}
int main(void){
 refresh_timer(NULL);assert(!s_worker&&created==0); /* No key: no TLS stack. */
 create_ok=false;assert(request(CMD_SET,"test-key",8)==ESP_ERR_NO_MEM&&!s_info.busy&&!s_info.has_key);
 create_ok=true;assert(request(CMD_SET,"test-key",8)==ESP_OK);assert(s_info.key_pending&&!s_info.has_key);drain();
 assert(!s_info.key_pending&&s_info.key_error==ESP_OK);
 assert(!s_worker&&!s_info.busy&&s_info.has_key&&fetches==1&&created==1);
 now=USAGE_REFRESH_MS-1;refresh_timer(NULL);assert(!s_worker);
 now=USAGE_REFRESH_MS;refresh_timer(NULL);assert(s_worker&&s_info.busy);drain();assert(fetches==2&&!s_worker);
 replace_in_fetch=true;assert(request(CMD_REFRESH,NULL,0)==ESP_OK);drain();
 assert(!s_info.has_key&&!s_info.has_snapshot&&!s_info.busy&&!s_worker&&!stored[0]);
 now+=USAGE_REFRESH_MS;refresh_timer(NULL);assert(!s_worker);
 store_error=99;assert(request(CMD_SET,"bad-save",8)==ESP_OK);assert(s_info.key_pending);drain();
 assert(!s_info.key_pending&&s_info.key_error==99&&!s_info.has_key&&!stored[0]);
 store_error=0;assert(request(CMD_SET,"first-key",9)==ESP_OK);
 assert(request(CMD_SET,"final-key",9)==ESP_OK);drain();
 assert(!strcmp(stored,"final-key")&&!s_info.key_pending&&s_info.key_error==ESP_OK);
 puts("PASS plan lifecycle: no idle TLS stack, OOM, periodic background refresh, concurrent key invalidation");
}
'''


def camera_source():
    s=r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
typedef unsigned TickType_t;
#define CAMERA_STATE_CLOSED 0
#define CAMERA_STATE_STREAMING 1
#define CAMERA_STATE_ERROR 2
#define CAMERA_CLOSE_WAIT_MS 100
#define pdMS_TO_TICKS(x) (x)
#define pdTRUE 1
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
static int state=CAMERA_STATE_STREAMING,s_worker_done,s_lock,s_held=-1,s_ready=0,freed;
static void *s_worker=(void *)1;static bool s_stop,done;static TickType_t now;
static int get_state(void){return state;}
static void set_state(int s){state=s;}
static int xSemaphoreTake(int sem,unsigned ticks){(void)sem;(void)ticks;return done;}
static TickType_t xTaskGetTickCount(void){return now;}
static void vTaskDelay(unsigned ticks){now+=ticks;}
static void free_slots(void){++freed;}
'''
    s+=function('components/camera/src/camera_dvp.c','camera_close')
    return s+r'''
int main(void){
 camera_close();assert(s_stop&&state==CAMERA_STATE_ERROR&&freed==0);
 s_worker=NULL;s_held=0;camera_close();assert(state==CAMERA_STATE_ERROR&&freed==0);
 s_held=-1;camera_close();assert(state==CAMERA_STATE_CLOSED&&freed==1&&s_ready==-1);
 camera_close();assert(freed==1);
 puts("PASS camera teardown: worker timeout remains retryable, consumer lease preserved, cleanup once");
}
'''


def decoder_syntax(work):
    # Full production decoder translation units, host compiler and SDK declaration
    # stubs only. This does not compile or link ESP firmware.
    stubs=work/'stubs';(stubs/'driver').mkdir(parents=True)
    (stubs/'driver/i2c_master.h').write_text('#pragma once\ntypedef void *i2c_master_bus_handle_t; typedef void *i2c_master_dev_handle_t;\n')
    (stubs/'esp_err.h').write_text('#pragma once\ntypedef int esp_err_t;\n')
    (stubs/'esp_heap_caps.h').write_text('''#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
#define MALLOC_CAP_8BIT 4
void *heap_caps_malloc(size_t, unsigned);
void *heap_caps_calloc(size_t, size_t, unsigned);
void *heap_caps_realloc(void *, size_t, unsigned);
void heap_caps_free(void *);
''')
    (stubs/'esp_timer.h').write_text('#pragma once\n#include <stdint.h>\nint64_t esp_timer_get_time(void);\n')
    (stubs/'esp_log.h').write_text('#pragma once\n'+''.join('#define ESP_LOG'+x+'(tag, ...) ((void)(tag))\n' for x in ['I','W','E','D']))
    includes=[stubs,ROOT/'components/media/src',ROOT/'components/media/include',ROOT/'components/camera/include',
              ROOT/'components/media/third_party',ROOT/'components/media/third_party/font',
              ROOT/'components/media/third_party/tjpgd',ROOT/'components/media/third_party/pngle']
    subprocess.run(['cc','-std=gnu17','-fsyntax-only','-Werror=implicit-function-declaration','-Werror=incompatible-pointer-types',
                    *['-I'+str(x) for x in includes],
                    *[str(ROOT/'components/media/src'/x) for x in ['audio_dec.c','picture.c','text_draw.c']]],check=True)
    print('PASS host syntax: full audio/picture/text decoders with SDK declaration stubs',flush=True)

with tempfile.TemporaryDirectory(prefix='box3-lifecycle-tests-') as directory:
    work=Path(directory)
    decoder_syntax(work)
    for name,source in [('gallery',gallery_source()),('settings',settings_source()),('plan',plan_source()),('camera',camera_source())]:
        file=work/(name+'.c');file.write_text(source);run(work,name,[file])
