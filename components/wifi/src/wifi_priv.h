#pragma once
#include <stddef.h>
#include <stdbool.h>
#include "wifi.h"

#define WIFI_SSID_MAX 32   /* bytes, excluding NUL */
#define WIFI_PASS_MAX 64   /* 8..63 passphrase or 64 hex PSK */

/* wifi_store.c (NVS namespace "box3_wifi"). Caller must have run nvs_flash_init. */
esp_err_t wifi_store_load(char ssid[WIFI_SSID_MAX + 1], char pass[WIFI_PASS_MAX + 1]);
esp_err_t wifi_store_save(const char *ssid, const char *pass);
esp_err_t wifi_store_erase(void);

/* wifi_cfgfile.c: pure C, no IDF deps beyond esp_err.h (host-testable). */
esp_err_t wifi_cfgfile_parse(const char *buf, size_t len,
                             char ssid[WIFI_SSID_MAX + 1], char pass[WIFI_PASS_MAX + 1]);
esp_err_t wifi_cfgfile_read(const char *path,
                            char ssid[WIFI_SSID_MAX + 1], char pass[WIFI_PASS_MAX + 1]);

/* wifi_scan.c */
void      wifi_scan_reset(void);
esp_err_t wifi_scan_kick(void);            /* esp_wifi_scan_start, non-blocking */
void      wifi_scan_on_done(void);         /* call from WIFI_EVENT_SCAN_DONE */
int       wifi_scan_copy(wifi_ap_t *out, int max);

/* wifi.c internals used by wifi_scan.c */
void wifi_priv_scan_finished(void);

/* Wipe a secret buffer so the compiler can't elide it. */
void wifi_secure_zero(void *p, size_t n);
