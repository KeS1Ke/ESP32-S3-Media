/* NVS credential storage (namespace "box3_wifi", keys "ssid"/"pass").
 * Credentials live only in NVS (enable NVS encryption for at-rest protection). */
#include <string.h>
#include "nvs.h"
#include "wifi_priv.h"

#define NS "box3_wifi"

esp_err_t wifi_store_load(char ssid[WIFI_SSID_MAX + 1], char pass[WIFI_PASS_MAX + 1])
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    if (err != ESP_OK) return err;              /* NOT_FOUND when never written */
    size_t sl = WIFI_SSID_MAX + 1, pl = WIFI_PASS_MAX + 1;
    err = nvs_get_str(h, "ssid", ssid, &sl);
    if (err == ESP_OK) {
        err = nvs_get_str(h, "pass", pass, &pl);
        if (err == ESP_ERR_NVS_NOT_FOUND) { pass[0] = '\0'; err = ESP_OK; }
    }
    nvs_close(h);
    if (err != ESP_OK || ssid[0] == '\0') {
        wifi_secure_zero(pass, WIFI_PASS_MAX + 1);
        return err != ESP_OK ? err : ESP_ERR_NVS_NOT_FOUND;
    }
    return ESP_OK;
}

esp_err_t wifi_store_save(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_str(h, "ssid", ssid);
    if (err == ESP_OK) err = nvs_set_str(h, "pass", pass ? pass : "");
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

esp_err_t wifi_store_erase(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;
    err = nvs_erase_all(h);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}
