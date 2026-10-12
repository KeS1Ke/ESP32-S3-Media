/* ESP32-BOX3 Wi-Fi STA HAL -- API v1.0 (FROZEN, see ESP32-BOX3-wifi-design.md §2).
 * Changes require whole-team agreement + QC review. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef enum { WIFI_ST_OFF, WIFI_ST_IDLE, WIFI_ST_SCANNING, WIFI_ST_CONNECTING,
               WIFI_ST_CONNECTED, WIFI_ST_FAILED } wifi_state_t;
typedef struct { char ssid[33]; int8_t rssi; uint8_t secure; } wifi_ap_t;
typedef struct { wifi_state_t state; char ssid[33]; int8_t rssi; uint32_t ip; } wifi_status_t;

esp_err_t wifi_init(void);                       /* nvs/netif/event loop，自动连已存凭据 */
esp_err_t wifi_set_enabled(bool on);
esp_err_t wifi_scan_start(void);                 /* 异步 */
int       wifi_scan_results(wifi_ap_t *out, int max);
esp_err_t wifi_connect(const char *ssid, const char *pass, bool save);
esp_err_t wifi_forget(void);
esp_err_t wifi_import_cfgfile(void);            /* 读 SD wifi.txt → NVS，成功返回 ESP_OK */
void      wifi_get_status(wifi_status_t *out);   /* 线程安全快照，UI 轮询 */
uint32_t  wifi_status_seq(void);                 /* 变化计数，UI 去重 */

#ifdef __cplusplus
}
#endif
