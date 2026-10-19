/* Async scan: results cached, de-duplicated by SSID (strongest kept), sorted by RSSI. */
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "sdkconfig.h"
#include "wifi_priv.h"

static const char *TAG = "wifi_scan";
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static wifi_ap_t s_res[CONFIG_WIFI_MAX_SCAN];
static int s_n;

esp_err_t wifi_scan_kick(void)
{
    wifi_scan_config_t cfg = { .show_hidden = false, .scan_type = WIFI_SCAN_TYPE_ACTIVE };
    return esp_wifi_scan_start(&cfg, false);
}

static int cmp_rssi(const void *a, const void *b)
{
    return ((const wifi_ap_t *)b)->rssi - ((const wifi_ap_t *)a)->rssi;
}

void wifi_scan_on_done(void)
{
    uint16_t n = 0;
    esp_err_t err = esp_wifi_scan_get_ap_num(&n);
    if (err != ESP_OK) { esp_wifi_clear_ap_list(); wifi_priv_scan_finished(err); return; }
    wifi_ap_record_t *rec = n ? calloc(n, sizeof(*rec)) : NULL;
    if (n && !rec) { esp_wifi_clear_ap_list(); wifi_priv_scan_finished(ESP_ERR_NO_MEM); return; }
    if (rec) err = esp_wifi_scan_get_ap_records(&n, rec);
    if (err != ESP_OK) { free(rec); esp_wifi_clear_ap_list(); wifi_priv_scan_finished(err); return; }

    /* This callback runs on the small default event-loop stack. Keep the
       de-duplication workspace off that stack, including during qsort/logging. */
    wifi_ap_t *tmp = heap_caps_calloc(CONFIG_WIFI_MAX_SCAN, sizeof(*tmp),
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!tmp) { free(rec); wifi_priv_scan_finished(ESP_ERR_NO_MEM); return; }
    int m = 0;
    for (int i = 0; i < n; i++) {
        const char *ss = (const char *)rec[i].ssid;
        if (!ss[0]) continue;
        /* The on-device form supports open and WPA personal networks only. */
        switch (rec[i].authmode) {
        case WIFI_AUTH_OPEN: case WIFI_AUTH_WPA_PSK: case WIFI_AUTH_WPA2_PSK:
        case WIFI_AUTH_WPA_WPA2_PSK: case WIFI_AUTH_WPA3_PSK: case WIFI_AUTH_WPA2_WPA3_PSK: break;
        default: continue;
        }
        int j;
        for (j = 0; j < m; j++) if (!strcmp(tmp[j].ssid, ss)) break;
        if (j < m) {
            if (rec[i].rssi > tmp[j].rssi) {
                tmp[j].rssi = rec[i].rssi;
                tmp[j].secure = rec[i].authmode != WIFI_AUTH_OPEN;
            }
            continue;
        }
        if (m == CONFIG_WIFI_MAX_SCAN) {         /* replace weakest if stronger */
            int w = 0;
            for (j = 1; j < m; j++) if (tmp[j].rssi < tmp[w].rssi) w = j;
            if (rec[i].rssi <= tmp[w].rssi) continue;
            j = w;
        } else j = m++;
        strlcpy(tmp[j].ssid, ss, sizeof(tmp[j].ssid));
        tmp[j].rssi = rec[i].rssi;
        tmp[j].secure = rec[i].authmode != WIFI_AUTH_OPEN && rec[i].authmode != WIFI_AUTH_OWE;
    }
    free(rec);
    qsort(tmp, m, sizeof(tmp[0]), cmp_rssi);
    taskENTER_CRITICAL(&s_mux);
    memcpy(s_res, tmp, m * sizeof(tmp[0]));
    s_n = m;
    taskEXIT_CRITICAL(&s_mux);
    free(tmp);
    ESP_LOGI(TAG, "scan done: %d APs", m);
    wifi_priv_scan_finished(ESP_OK);
}

int wifi_scan_copy(wifi_ap_t *out, int max)
{
    if (!out || max <= 0) return 0;
    taskENTER_CRITICAL(&s_mux);
    int n = s_n < max ? s_n : max;
    memcpy(out, s_res, n * sizeof(*out));
    taskEXIT_CRITICAL(&s_mux);
    return n;
}
