/* Captive DNS: every A/ANY query is answered with the AP address (192.168.4.1).
 * Own task, UDP/53 via lwIP sockets, exits when the AP session ends. */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "esp_log.h"
#include "wifi_priv.h"

static const char *TAG = "wifi_dns";
static volatile bool s_run;
static TaskHandle_t s_task;
static int s_sock = -1;

static void dns_task(void *arg)
{
    (void)arg;
    uint8_t q[512], r[528];
    while (s_run) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(s_sock, q, sizeof(q), 0, (struct sockaddr *)&from, &fl);
        if (n <= 0) continue;                         /* timeout -> re-check s_run */
        int m = wifi_dns_build_reply(q, (size_t)n, r, sizeof(r), WIFI_PROV_AP_IP_BE);
        if (m > 0) sendto(s_sock, r, (size_t)m, 0, (struct sockaddr *)&from, fl);
    }
    close(s_sock);
    s_sock = -1;
    s_task = NULL;
    vTaskDelete(NULL);
}

esp_err_t wifi_dns_start(void)
{
    if (s_task) return ESP_OK;
    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sock < 0) return ESP_FAIL;
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(53),
                             .sin_addr.s_addr = htonl(INADDR_ANY) };
    struct timeval tv = { .tv_sec = 0, .tv_usec = 500000 };
    setsockopt(s_sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    if (bind(s_sock, (struct sockaddr *)&a, sizeof(a)) != 0) {
        ESP_LOGE(TAG, "bind :53 failed (errno %d)", errno);
        close(s_sock);
        s_sock = -1;
        return ESP_FAIL;
    }
    s_run = true;
    if (xTaskCreate(dns_task, "wifi_dns", 3072, NULL, 5, &s_task) != pdPASS) {
        s_run = false;
        close(s_sock);
        s_sock = -1;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void wifi_dns_stop(void)
{
    s_run = false;
    for (int i = 0; s_task && i < 20; i++) vTaskDelay(pdMS_TO_TICKS(50));  /* <= 1 s */
}
