/* Shared firmware/host form validation; body ownership remains with transport. */
#include <stdlib.h>
#include "wifi_priv.h"

esp_err_t wifi_plan_key_form(const char *body, size_t length, const char *session,
                             char *mask, size_t cap, bool *has_key)
{
    char token[WIFI_PROV_TOKEN_LEN + 2] = {0};
    char action[16] = {0}, plan[32] = {0};
    /* Key stays off the httpd stack; that task is already tight. */
    char *key = calloc(1, 257);
    if (!key) return ESP_ERR_NO_MEM;
    esp_err_t err = ESP_ERR_INVALID_ARG;
    int tl = wifi_form_get(body, length, "token", token, sizeof(token));
    if (tl != WIFI_PROV_TOKEN_LEN || !wifi_ct_streq(token, session, WIFI_PROV_TOKEN_LEN)) {
        err = ESP_ERR_INVALID_STATE;
        goto out;
    }
    int al = wifi_form_get(body, length, "action", action, sizeof(action));
    int pl = wifi_form_get(body, length, "plan", plan, sizeof(plan));
    int kl = wifi_form_get(body, length, "key", key, 257);
    if (al <= 0 || pl <= 0 || kl == -1 || kl == -2) goto out;
    err = wifi_plan_key_handle(action, plan, key, kl > 0 ? (size_t)kl : 0,
                               mask, cap, has_key);
out:
    wifi_secure_zero(key, 257);
    free(key);
    wifi_secure_zero(token, sizeof(token));
    return err;
}
