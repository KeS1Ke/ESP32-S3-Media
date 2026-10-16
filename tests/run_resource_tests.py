"""Host-only resource admission/failure cleanup tests; no ESP build."""
import tempfile
from pathlib import Path
from run_voice_tests import ROOT, function, run

source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include "resource_policy.h"
typedef int esp_err_t;
typedef enum { RESOURCE_VOICE, RESOURCE_REMOTE } resource_feature_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_NO_MEM 2
#define portMAX_DELAY 0
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGW(...) ((void)0)
static int startup=1,held;
static void *reserve;
static bool alloc_ok=true;
static resource_memory_t available;
static resource_memory_t memory(void){return available;}
static void resource_guard_log(const char *phase){(void)phase;}
static void xSemaphoreTake(int handle,int timeout){(void)handle;(void)timeout;assert(!held);held=1;}
static void xSemaphoreGive(int handle){(void)handle;assert(held);held=0;}
static void *heap_caps_malloc(size_t size,int caps){assert(size==RESOURCE_RESERVE&&caps==3&&held);return alloc_ok?(void *)1:NULL;}
static void heap_caps_free(void *p){assert(p==(void *)1&&held);}
'''
for name in ['resource_guard_begin','resource_guard_end']:
    source += '\n'+function('components/resource_guard/src/resource_guard.c', name)
source += r'''
int main(void){
 available=(resource_memory_t){96*1024,32*1024,4608*1024,2048*1024};
 assert(resource_guard_begin(RESOURCE_VOICE)==ESP_OK&&held&&reserve);
 resource_guard_end();assert(!held&&!reserve);
 --available.internal_free;assert(resource_guard_begin(RESOURCE_VOICE)==ESP_ERR_NO_MEM&&!held);
 assert(resource_guard_begin(RESOURCE_REMOTE)==ESP_OK);resource_guard_end();
 available.internal_free=96*1024;--available.psram_largest;
 assert(resource_guard_begin(RESOURCE_VOICE)==ESP_ERR_NO_MEM&&!held);
 available.psram_largest=2048*1024;--available.psram_free;
 assert(resource_guard_begin(RESOURCE_VOICE)==ESP_ERR_NO_MEM&&!held);
 available.psram_free=4608*1024;available.internal_largest=16*1024;
 assert(resource_guard_begin(RESOURCE_REMOTE)==ESP_ERR_NO_MEM&&!held);
 available.internal_largest=32*1024;alloc_ok=false;
 assert(resource_guard_begin(RESOURCE_VOICE)==ESP_ERR_NO_MEM&&!held&&!reserve);
 alloc_ok=true;assert(resource_guard_begin(RESOURCE_REMOTE)==ESP_OK);resource_guard_end();
 startup=0;assert(resource_guard_begin(RESOURCE_REMOTE)==ESP_ERR_INVALID_STATE&&!held);
 puts("PASS resource guard: RAM/PSRAM boundaries, fragmentation, reserve failure, release, retry");
}
'''
with tempfile.TemporaryDirectory(prefix='box3-resource-tests-') as directory:
    work=Path(directory);file=work/'resources.c';file.write_text(source)
    run(work,'resources',[file],['components/resource_guard/src'])
