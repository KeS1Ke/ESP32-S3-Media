#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

enum { WIFI_EVENT_SCAN_DONE, WIFI_EVENT_STA_START, WIFI_EVENT_STA_STOP, WIFI_EVENT_STA_DISCONNECTED,
       IP_EVENT_STA_GOT_IP };
enum { WIFI_AUTH_OPEN, WIFI_AUTH_WPA_PSK, WIFI_AUTH_WPA2_PSK, WIFI_AUTH_WPA_WPA2_PSK,
       WIFI_AUTH_WPA3_PSK, WIFI_AUTH_WPA2_WPA3_PSK, WIFI_AUTH_OWE };
enum { WIFI_REASON_AUTH_FAIL, WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT, WIFI_REASON_HANDSHAKE_TIMEOUT,
       WIFI_REASON_MIC_FAILURE, WIFI_REASON_CONNECTION_FAIL };
enum { WIFI_ALL_CHANNEL_SCAN, WIFI_CONNECT_AP_BY_SIGNAL, WIFI_IF_STA, WIFI_MODE_STA, WIFI_STORAGE_RAM,
       WPA3_SAE_PWE_BOTH, WIFI_SCAN_TYPE_ACTIVE };
typedef struct { uint8_t reason; } wifi_event_sta_disconnected_t;
typedef struct { int unused; } wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() {0}
typedef struct { uint8_t ssid[33]; int8_t rssi; int authmode; } wifi_ap_record_t;
typedef struct {
    struct {
        uint8_t ssid[32], password[64];
        struct { int authmode; } threshold;
        struct { bool capable; } pmf_cfg;
        int sae_pwe_h2e, scan_method, sort_method;
    } sta;
} wifi_config_t;
typedef struct { bool show_hidden; int scan_type; } wifi_scan_config_t;
esp_err_t esp_wifi_init(const wifi_init_config_t *initial);
esp_err_t esp_wifi_deinit(void);
esp_err_t esp_wifi_start(void);
esp_err_t esp_wifi_stop(void);
esp_err_t esp_wifi_set_storage(int storage);
esp_err_t esp_wifi_set_mode(int mode);
esp_err_t esp_wifi_set_config(int iface, wifi_config_t *configuration);
esp_err_t esp_wifi_connect(void);
esp_err_t esp_wifi_disconnect(void);
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *info);
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *config, bool blocking);
esp_err_t esp_wifi_scan_get_ap_num(uint16_t *count);
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *count, wifi_ap_record_t *out);
esp_err_t esp_wifi_clear_ap_list(void);
