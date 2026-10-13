/* Host stub for settings_store: persists to ./sim_settings.txt (or
   $BOX3_SIM_SETTINGS) so the simulator also keeps settings across restarts. */
#include "settings_store.h"
#include <stdio.h>
#include <stdlib.h>

static const char *path(void)
{
    const char *p = getenv("BOX3_SIM_SETTINGS");
    return p && *p ? p : "sim_settings.txt";
}
esp_err_t settings_control_start(void);
esp_err_t settings_store_init(void) { return settings_control_start(); }
esp_err_t settings_store_load(settings_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    FILE *f = fopen(path(), "r");
    if (!f) return ESP_OK;
    int r, a;
    if (fscanf(f, "rot=%d acc=%d", &r, &a) == 2) { out->auto_rotate = r; out->accent_cyan = a; }
    fclose(f);
    return ESP_OK;
}
esp_err_t settings_store_save(const settings_t *in)
{
    if (!in) return ESP_ERR_INVALID_ARG;
    FILE *f = fopen(path(), "w");
    if (!f) return ESP_FAIL;
    fprintf(f, "rot=%d acc=%d\n", in->auto_rotate ? 1 : 0, in->accent_cyan ? 1 : 0);
    fclose(f);
    return ESP_OK;
}
