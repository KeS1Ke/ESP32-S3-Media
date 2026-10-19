"""A received 401/403 must not be hidden by the HTTP client's error code."""
from pathlib import Path
import tempfile
from run_voice_tests import function, run

source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int esp_err_t;
enum {ESP_OK,ESP_FAIL,ESP_ERR_INVALID_ARG,ESP_ERR_INVALID_STATE,ESP_ERR_NO_MEM,
      ESP_ERR_HTTP_CONNECT,ESP_ERR_NOT_SUPPORTED};
typedef enum {OPENCODE_GO_OK,OPENCODE_GO_NO_KEY,OPENCODE_GO_AUTH,
              OPENCODE_GO_FORBIDDEN,OPENCODE_GO_HTTP,OPENCODE_GO_PARSE} opencode_go_result_t;
typedef struct {int percent;} win_t;
typedef struct {win_t rolling,weekly,monthly;} usage_snapshot_t;
typedef struct {char *buf;size_t cap,len;} resp_acc_t;
static bool s_abort_fetch;
static const char *TAG="test";
#define RESP_CAP 8192
#define AUTH_CAP 320
#define CONFIG_PLAN_MONITOR_OPENCODE_TIMEOUT_MS 15000
#define OPENCODE_GO_USAGE_URL "https://example.invalid/usage"
enum {HTTP_ADDR_TYPE_INET,HTTP_ADDR_TYPE_INET6,HTTP_METHOD_GET};
typedef int esp_http_client_addr_type_t;
typedef void *esp_http_client_handle_t;
typedef struct {const char *url;int method,timeout_ms,crt_bundle_attach,event_handler,addr_type;
                void *user_data;bool keep_alive_enable;} esp_http_client_config_t;
static int esp_crt_bundle_attach,http_event;
static int transport,status,attempts;
static void log_stub(const char *tag,const char *fmt,...){(void)tag;(void)fmt;}
#define ESP_LOGW(...) log_stub(__VA_ARGS__)
#define ESP_LOGI(...) log_stub(__VA_ARGS__)
static const char *esp_err_to_name(int err){(void)err;return "error";}
static void plan_monitor_secure_zero(void *p,size_t n){memset(p,0,n);}
static void *esp_http_client_init(const esp_http_client_config_t *cfg){(void)cfg;++attempts;return (void *)1;}
static void esp_http_client_set_header(void *p,const char *k,const char *v){(void)p;(void)k;(void)v;}
static int esp_http_client_perform(void *p){(void)p;return transport;}
static int esp_http_client_get_status_code(void *p){(void)p;return status;}
static void esp_http_client_cleanup(void *p){(void)p;}
static int opencode_go_parse_body(const char *p,size_t n,usage_snapshot_t *out)
{(void)p;(void)n;(void)out;return ESP_OK;}
'''
source += function('components/plan_monitor/src/opencode_go.c', 'opencode_go_fetch')
source += r'''
int main(void){
 usage_snapshot_t out;opencode_go_result_t result;
 status=401;transport=ESP_ERR_NOT_SUPPORTED;
 assert(opencode_go_fetch("test-key",&out,1,&result)!=ESP_OK&&result==OPENCODE_GO_AUTH&&attempts==1);
 status=403;transport=ESP_FAIL;
 assert(opencode_go_fetch("test-key",&out,1,&result)!=ESP_OK&&result==OPENCODE_GO_FORBIDDEN);
 status=200;transport=ESP_FAIL;
 assert(opencode_go_fetch("test-key",&out,1,&result)!=ESP_OK&&result==OPENCODE_GO_HTTP);
 status=0;transport=ESP_ERR_HTTP_CONNECT;attempts=0;
 assert(opencode_go_fetch("test-key",&out,1,&result)!=ESP_OK&&result==OPENCODE_GO_HTTP&&attempts==2);
 status=200;transport=ESP_OK;
 assert(opencode_go_fetch("test-key",&out,1,&result)==ESP_OK&&result==OPENCODE_GO_OK);
 puts("PASS usage HTTP: auth/permission status survives transport error, incomplete 200 fails, connect retries");
}
'''
with tempfile.TemporaryDirectory(prefix='box3-usage-http-tests-') as directory:
    work=Path(directory); file=work/'usage.c'; file.write_text(source)
    run(work,'usage',[file])
