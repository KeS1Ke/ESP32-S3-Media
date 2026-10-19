"""Exercise scan workspace cleanup and cached results on allocation failures."""
from pathlib import Path
import tempfile
from run_voice_tests import function, run

source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NO_MEM 1
#define CONFIG_WIFI_MAX_SCAN 2
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGI(...) ((void)0)
#define taskENTER_CRITICAL(...) ((void)0)
#define taskEXIT_CRITICAL(...) ((void)0)
enum {WIFI_AUTH_OPEN,WIFI_AUTH_WPA_PSK,WIFI_AUTH_WPA2_PSK,WIFI_AUTH_WPA_WPA2_PSK,
      WIFI_AUTH_WPA3_PSK,WIFI_AUTH_WPA2_WPA3_PSK,WIFI_AUTH_OWE};
typedef struct {char ssid[33];int8_t rssi;bool secure;} wifi_ap_t;
typedef struct {uint8_t ssid[33];int8_t rssi;int authmode;} wifi_ap_record_t;
static wifi_ap_t s_res[CONFIG_WIFI_MAX_SCAN];
static int s_n, outcome, live, allocation, fail_at, clears;
static uint16_t ap_count=4;
static const wifi_ap_record_t aps[]={
 {"one",-80,WIFI_AUTH_OPEN},{"one",-30,WIFI_AUTH_WPA2_PSK},
 {"two",-60,WIFI_AUTH_OPEN},{"three",-40,WIFI_AUTH_OPEN}};
static void *test_calloc(size_t n,size_t size){
 if(++allocation==fail_at)return NULL;
 void *p=calloc(n,size);if(p)++live;return p;
}
static void test_free(void *p){if(p)--live;free(p);}
static void *heap_caps_calloc(size_t n,size_t size,int caps)
{assert(caps==3);return test_calloc(n,size);}
#define calloc test_calloc
#define free test_free
static int esp_wifi_scan_get_ap_num(uint16_t *n){*n=ap_count;return ESP_OK;}
static int esp_wifi_scan_get_ap_records(uint16_t *n,wifi_ap_record_t *out)
{memcpy(out,aps,*n*sizeof(*out));return ESP_OK;}
static void esp_wifi_clear_ap_list(void){++clears;}
static void wifi_priv_scan_finished(int err){outcome=err;}
static void strlcpy(char *dst,const char *src,size_t n){snprintf(dst,n,"%s",src);}
'''
for name in ['cmp_rssi', 'wifi_scan_on_done']:
    source += '\n' + function('components/wifi/src/wifi_scan.c', name)
source += r'''
int main(void){
 wifi_scan_on_done();assert(outcome==ESP_OK && live==0 && s_n==2);
 assert(!strcmp(s_res[0].ssid,"one") && s_res[0].rssi==-30 && s_res[0].secure);
 assert(!strcmp(s_res[1].ssid,"three"));
 allocation=0;fail_at=1;wifi_scan_on_done();
 assert(outcome==ESP_ERR_NO_MEM && live==0 && clears==1 && s_n==2);
 allocation=0;fail_at=2;wifi_scan_on_done();
 assert(outcome==ESP_ERR_NO_MEM && live==0 && s_n==2);
 allocation=0;fail_at=0;ap_count=0;wifi_scan_on_done();
 assert(outcome==ESP_OK && live==0 && s_n==0);
 puts("PASS scan: strongest deduplicated results, both OOM paths, empty scan, workspace freed");
}
'''
with tempfile.TemporaryDirectory(prefix='box3-scan-tests-') as directory:
    work=Path(directory); file=work/'scan.c'; file.write_text(source)
    run(work,'scan',[file])
