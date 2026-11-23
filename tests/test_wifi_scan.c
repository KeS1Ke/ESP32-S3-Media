#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int live, allocation, fail_at;
static void *test_calloc(size_t count, size_t size)
{
    if (++allocation == fail_at) return NULL;
    void *buffer = calloc(count, size);
    if (buffer) ++live;
    return buffer;
}
static void test_free(void *buffer)
{
    if (buffer) --live;
    free(buffer);
}
static size_t host_strlcpy(char *dst, const char *src, size_t size)
{
    const size_t length = strlen(src);
    if (size) snprintf(dst, size, "%s", src);
    return length;
}
#define calloc test_calloc
#define free test_free
#define strlcpy host_strlcpy
#define taskENTER_CRITICAL portENTER_CRITICAL
#define taskEXIT_CRITICAL portEXIT_CRITICAL
#include "../components/wifi/src/wifi_scan.c"
#undef calloc
#undef free

static esp_err_t outcome;
static int clears;
static uint16_t ap_count = 4;
static const wifi_ap_record_t aps[] = {
    {"one", -80, WIFI_AUTH_OPEN}, {"one", -30, WIFI_AUTH_WPA2_PSK},
    {"two", -60, WIFI_AUTH_OPEN}, {"three", -40, WIFI_AUTH_OPEN},
};

void portENTER_CRITICAL(portMUX_TYPE *mux) { assert(mux->depth++ == 0); }
void portEXIT_CRITICAL(portMUX_TYPE *mux) { assert(--mux->depth == 0); }
void *heap_caps_calloc(size_t count, size_t size, unsigned caps)
{
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    return test_calloc(count, size);
}
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *config, bool blocking)
{
    assert(!blocking && !config->show_hidden && config->scan_type == WIFI_SCAN_TYPE_ACTIVE);
    return ESP_OK;
}
esp_err_t esp_wifi_scan_get_ap_num(uint16_t *count) { *count = ap_count; return ESP_OK; }
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *count, wifi_ap_record_t *out)
{
    assert(*count <= sizeof(aps) / sizeof(aps[0]));
    memcpy(out, aps, *count * sizeof(*out));
    return ESP_OK;
}
esp_err_t esp_wifi_clear_ap_list(void) { ++clears; return ESP_OK; }
void wifi_priv_scan_finished(esp_err_t err) { outcome = err; }

int main(void)
{
    assert(wifi_scan_kick() == ESP_OK);
    wifi_scan_on_done();
    wifi_ap_t results[CONFIG_WIFI_MAX_SCAN];
    assert(outcome == ESP_OK && live == 0 && wifi_scan_copy(results, CONFIG_WIFI_MAX_SCAN) == 2);
    assert(!strcmp(results[0].ssid, "one") && results[0].rssi == -30 && results[0].secure);
    assert(!strcmp(results[1].ssid, "three"));
    assert(wifi_scan_copy(results, 1) == 1 && wifi_scan_copy(NULL, 2) == 0);
    allocation = 0;
    fail_at = 1;
    wifi_scan_on_done();
    assert(outcome == ESP_ERR_NO_MEM && live == 0 && clears == 1 && wifi_scan_copy(results, 2) == 2);
    allocation = 0;
    fail_at = 2;
    wifi_scan_on_done();
    assert(outcome == ESP_ERR_NO_MEM && live == 0 && wifi_scan_copy(results, 2) == 2);
    allocation = 0;
    fail_at = 0;
    ap_count = 0;
    wifi_scan_on_done();
    assert(outcome == ESP_OK && live == 0 && wifi_scan_copy(results, 2) == 0);
    puts("PASS scan: strongest deduplicated results, both OOM paths, empty scan, workspace freed");
}
