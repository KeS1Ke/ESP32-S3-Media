#include "wifi.h"
#include "wifi_priv.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct HostMutex { bool held; };
static struct HostMutex queue_mutex;
static bool create_ok = true;
static void (*worker)(void *);
static int calls, scan_error;
static char got_ssid[WIFI_SSID_MAX + 1], got_pass[WIFI_PASS_MAX + 1];

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &queue_mutex; }
int xSemaphoreTake(SemaphoreHandle_t lock, TickType_t ticks)
{
    (void)ticks;
    assert(lock == &queue_mutex && !lock->held);
    lock->held = true;
    return pdPASS;
}
int xSemaphoreGive(SemaphoreHandle_t lock)
{
    assert(lock == &queue_mutex && lock->held);
    lock->held = false;
    return pdPASS;
}
int xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                unsigned priority, TaskHandle_t *handle)
{
    (void)name; (void)stack; (void)arg; (void)priority;
    assert(!worker && queue_mutex.held);
    if (!create_ok) return 0;
    worker = fn;
    *handle = (TaskHandle_t)&queue_mutex;
    return pdPASS;
}
void vTaskDelete(TaskHandle_t handle)
{
    assert(!handle && worker && !queue_mutex.held);
    worker = NULL;
}
esp_err_t wifi_set_enabled(bool on) { (void)on; ++calls; return ESP_OK; }
esp_err_t wifi_forget(void) { ++calls; return ESP_OK; }
esp_err_t wifi_scan_start(void) { ++calls; return scan_error; }
esp_err_t wifi_connect(const char *ssid, const char *pass, bool save)
{
    assert(save && !queue_mutex.held);
    ++calls;
    strcpy(got_ssid, ssid);
    strcpy(got_pass, pass);
    return ESP_OK;
}

static void drain(void)
{
    assert(worker);
    worker(NULL);
    assert(!worker);
}

int main(void)
{
    assert(wifi_request(WIFI_CMD_SCAN) == ESP_ERR_INVALID_STATE);
    assert(wifi_control_start() == ESP_OK);
    create_ok = false;
    assert(wifi_request(WIFI_CMD_SCAN) == ESP_ERR_NO_MEM && !worker);
    create_ok = true;
    assert(wifi_request(WIFI_CMD_CONNECT) == ESP_ERR_INVALID_ARG);
    assert(wifi_request_connect("", "") == ESP_ERR_INVALID_ARG);
    assert(wifi_request_connect("test", "short") == ESP_ERR_INVALID_ARG);
    char long_ssid[WIFI_SSID_MAX + 2], long_pass[WIFI_PASSWORD_MAX_BYTES + 2];
    memset(long_ssid, 's', sizeof(long_ssid) - 1);
    memset(long_pass, 'p', sizeof(long_pass) - 1);
    long_ssid[sizeof(long_ssid) - 1] = long_pass[sizeof(long_pass) - 1] = '\0';
    assert(wifi_request_connect(long_ssid, "") == ESP_ERR_INVALID_ARG);
    assert(wifi_request_connect("test", long_pass) == ESP_ERR_INVALID_ARG);
    char ssid[] = "Phone hotspot", pass[] = "password";
    assert(wifi_request_connect(ssid, pass) == ESP_OK);
    memset(pass, 'x', sizeof(pass) - 1);
    memset(ssid, 'x', sizeof(ssid) - 1);
    drain();
    assert(calls == 1 && !strcmp(got_ssid, "Phone hotspot") && !strcmp(got_pass, "password"));
    assert(wifi_request_connect("open", "") == ESP_OK);
    drain();
    assert(!got_pass[0]);
    for (int i = 0; i < 8; ++i) assert(wifi_request(WIFI_CMD_SCAN) == ESP_OK);
    assert(wifi_request_connect("test", "password") == ESP_ERR_NO_MEM);
    scan_error = ESP_FAIL;
    drain();
    uint32_t seq;
    wifi_command_t command;
    esp_err_t error;
    wifi_request_status(&seq, &command, &error);
    assert(seq == 10 && command == WIFI_CMD_SCAN && error == ESP_FAIL && calls == 10);
    puts("PASS Wi-Fi command validation, copied credentials, queue capacity, retire/restart and async errors");
}
