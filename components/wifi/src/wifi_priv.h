#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "wifi.h"

#define WIFI_SSID_MAX 32   /* bytes, excluding NUL */
#define WIFI_PASS_MAX 64
#define WIFI_PROV_AP_IP      "192.168.4.1"
#define WIFI_PROV_AP_IP_BE   0x0104A8C0u   /* 192.168.4.1 as stored in memory (LE host) */
#define WIFI_PROV_TOKEN_LEN  32            /* hex chars */

/* wifi_store.c (NVS namespace "box3_wifi"). */
esp_err_t wifi_store_load(char ssid[WIFI_SSID_MAX + 1], char pass[WIFI_PASS_MAX + 1]);
esp_err_t wifi_store_save(const char *ssid, const char *pass);
esp_err_t wifi_store_erase(void);

/* wifi_scan.c */
void      wifi_scan_reset(void);
esp_err_t wifi_scan_kick(void);
void      wifi_scan_on_done(void);
int       wifi_scan_copy(wifi_ap_t *out, int max);

/* wifi.c internals */
void      wifi_priv_scan_finished(void);
void      wifi_priv_bump_seq(void);
uint8_t   wifi_priv_last_reason(void);
esp_err_t wifi_priv_save_target(void);       /* persist the current STA target to NVS */
void      wifi_priv_restore_saved(void);     /* drop current target, go back to NVS creds */
bool      wifi_priv_started(void);

/* wifi_prov.c -> portal */
bool      wifi_prov_check_token(const char *tok);   /* constant-time, snapshot-compared */
/* Copy the current session token (valid while prov active) under the same lock
   the rotation command writes it with, so a handler streaming a response can
   never observe a half-updated token. */
void      wifi_prov_token_copy(char out[WIFI_PROV_TOKEN_LEN + 1]);
esp_err_t wifi_prov_submit(const char *ssid, const char *pass);
void      wifi_prov_note_bad_submit(void);

/* wifi_portal.c / wifi_dns.c */
esp_err_t wifi_portal_start(void);
void      wifi_portal_stop(void);
esp_err_t wifi_dns_start(void);
void      wifi_dns_stop(void);

/* wifi_util.c (pure C) */
void   wifi_secure_zero(void *p, size_t n);
bool   wifi_ct_streq(const char *a, const char *b, size_t n);
int    wifi_urldecode(const char *in, size_t inlen, char *out, size_t cap); /* len, -1 bad, -2 too long */
int    wifi_form_get(const char *body, size_t len, const char *key, char *out, size_t cap); /* -3 missing */
size_t wifi_json_escape(const char *in, char *out, size_t cap);
int    wifi_dns_build_reply(const uint8_t *q, size_t qlen, uint8_t *out, size_t cap, uint32_t ip_be);
void   wifi_rand_token_hex(const uint8_t raw[16], char out[33]);
void   wifi_rand_ap_pass(const uint8_t raw[8], char out[9]);

/* Optional plan-key route; INVALID_STATE means expired/invalid session. */
esp_err_t wifi_plan_key_form(const char *body, size_t length, const char *session,
                             char *mask, size_t cap, bool *has_key);
