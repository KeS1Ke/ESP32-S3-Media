/* Test-only esp_log shim: the handlers' logs go to stdout so the test log
 * carries the firmware's own timeout/validation messages. */
#pragma once

#include <stdint.h>
#include <stdio.h>

#define ESP_LOGE(tag, fmt, ...) printf("[E] %s: " fmt "\n", (tag), ##__VA_ARGS__)
#define ESP_LOGW(tag, fmt, ...) printf("[W] %s: " fmt "\n", (tag), ##__VA_ARGS__)
#define ESP_LOGI(tag, fmt, ...) printf("[I] %s: " fmt "\n", (tag), ##__VA_ARGS__)
#define ESP_LOGD(tag, fmt, ...) ((void)0)

/* Monotonic milliseconds. The test controls this clock (portal_fakes.c). */
uint32_t esp_log_timestamp(void);
