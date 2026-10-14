/* Test-only esp_wifi shim: wifi_portal.c only uses the disconnect-reason
 * constants in reason_str(). Values match ESP-IDF. */
#pragma once

#define WIFI_REASON_MIC_FAILURE               14
#define WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT    15
#define WIFI_REASON_NO_AP_FOUND               201
#define WIFI_REASON_AUTH_FAIL                 202
#define WIFI_REASON_HANDSHAKE_TIMEOUT         204
