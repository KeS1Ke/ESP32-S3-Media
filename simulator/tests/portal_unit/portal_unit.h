/* Test-support surface shared by portal_fakes.c and portal_unit_test.c:
 * the wifi_priv.h doubles the portal handlers link against. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "wifi_priv.h"

/* token / provisioning doubles */
void pu_set_token(const char *tok);
const char *pu_get_token(void);
void pu_set_prov(const wifi_prov_status_t *st);
void pu_set_sta(const wifi_status_t *st);
void pu_set_reason(uint8_t r);
void pu_set_aps(const char *const *ssids, const int *rssi, int n);
bool pu_scan_kicked(void);
void pu_clear_scan_kicked(void);
void pu_reset_wifi_doubles(void);

/* observed submit / bad-token counters */
extern int g_submit_calls;
extern char g_submit_ssid[WIFI_SSID_MAX + 1];
extern char g_submit_pass[WIFI_PASS_MAX + 1];
extern int g_bad_submits;
extern int g_plan_key_calls;   /* wifi_plan_key_handle() calls (pr-8 harness) */
