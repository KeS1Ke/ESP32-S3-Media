/* ESP32-BOX3 Wi-Fi HAL: asynchronous device UI and captive portal page. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef enum { WIFI_ST_OFF, WIFI_ST_IDLE, WIFI_ST_SCANNING, WIFI_ST_CONNECTING,
               WIFI_ST_CONNECTED, WIFI_ST_FAILED } wifi_state_t;
typedef struct { char ssid[33]; int8_t rssi; uint8_t secure; } wifi_ap_t;
typedef struct { wifi_state_t state; char ssid[33]; int8_t rssi; uint32_t ip; esp_err_t error; } wifi_status_t;

typedef enum { WIFI_PROV_OFF, WIFI_PROV_WAITING, WIFI_PROV_CLIENT, WIFI_PROV_CONNECTING,
               WIFI_PROV_DONE, WIFI_PROV_FAILED, WIFI_PROV_TIMEOUT } wifi_prov_state_t;
typedef struct {
    wifi_prov_state_t state;
    char ap_ssid[33];
    char ap_pass[16];          /* 仅供屏幕显示 */
    char target_ssid[33];      /* 用户在网页上选的 */
    uint16_t seconds_left;
    uint8_t clients;
} wifi_prov_status_t;

esp_err_t wifi_init(void);                      /* No credentials: STA idle; set up on device. */
esp_err_t wifi_set_enabled(bool on);
esp_err_t wifi_scan_start(void);
int       wifi_scan_results(wifi_ap_t *out, int max);
esp_err_t wifi_connect(const char *ssid, const char *pass, bool save);  /* Worker API; save only after GOT_IP. */
esp_err_t wifi_forget(void);
void      wifi_get_status(wifi_status_t *out);
uint32_t  wifi_status_seq(void);                /* STA 与 prov 任一变化都 +1 */

esp_err_t wifi_prov_start(void);                /* 开 APSTA + DNS + HTTP；已开则只重置计时（同一会话） */
esp_err_t wifi_prov_stop(void);
void      wifi_prov_get_status(wifi_prov_status_t *out);

/* Additive UI command API. Non-blocking; poll existing snapshots for results.
   Lifecycle functions above remain synchronous for worker/internal callers. */
typedef enum { WIFI_CMD_ENABLE, WIFI_CMD_DISABLE, WIFI_CMD_PROV_START,
               WIFI_CMD_PROV_STOP, WIFI_CMD_FORGET, WIFI_CMD_SCAN, WIFI_CMD_CONNECT } wifi_command_t;
esp_err_t wifi_request(wifi_command_t command);
esp_err_t wifi_request_connect(const char *ssid, const char *pass);
/* Completion of the queued operation; scan completion has a separate snapshot. */
void wifi_request_status(uint32_t *seq, wifi_command_t *command, esp_err_t *error);
void wifi_scan_status(uint32_t *seq, bool *busy, esp_err_t *error);

#ifdef __cplusplus
}
#endif
