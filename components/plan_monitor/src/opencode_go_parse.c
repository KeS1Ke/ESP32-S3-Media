/* Pure-ish JSON parse for OpenCode Go /usage (uses cJSON). No logging of body. */
#include <string.h>
#include <stdlib.h>
#include "cJSON.h"
#include "plan_monitor.h"

static void secure_zero(void *p, size_t n)
{
    volatile unsigned char *v = (volatile unsigned char *)p;
    while (n--) *v++ = 0;
}

static usage_win_status_t map_status(const char *s)
{
    if (!s) return USAGE_WIN_UNKNOWN;
    if (strcmp(s, "ok") == 0) return USAGE_WIN_OK;
    if (strcmp(s, "rate-limited") == 0) return USAGE_WIN_RATE_LIMITED;
    return USAGE_WIN_UNKNOWN;
}

static void fill_window(cJSON *obj, usage_window_t *w)
{
    memset(w, 0, sizeof(*w));
    w->status = USAGE_WIN_UNKNOWN;
    w->percent = 0;
    if (!cJSON_IsObject(obj)) return;

    const cJSON *st = cJSON_GetObjectItemCaseSensitive(obj, "status");
    if (cJSON_IsString(st) && st->valuestring)
        w->status = map_status(st->valuestring);

    const cJSON *pct = cJSON_GetObjectItemCaseSensitive(obj, "percent");
    if (cJSON_IsNumber(pct)) {
        double v = pct->valuedouble;
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        w->percent = (int)v;   /* API already floors; keep int */
    }

    if (!cJSON_IsNumber(pct)) w->status = USAGE_WIN_UNKNOWN;

    const cJSON *ra = cJSON_GetObjectItemCaseSensitive(obj, "resetsAt");
    if (cJSON_IsString(ra) && ra->valuestring) {
        strncpy(w->resets_at, ra->valuestring, USAGE_RESETS_AT_MAX);
        w->resets_at[USAGE_RESETS_AT_MAX] = '\0';
    }
}

esp_err_t opencode_go_parse_body(const char *json, size_t len, usage_snapshot_t *out)
{
    if (!json || !out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));

    /* cJSON_ParseWithLength needs a contiguous buffer; tolerate non-NUL input. */
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) return ESP_ERR_INVALID_RESPONSE;

    esp_err_t err = ESP_ERR_INVALID_RESPONSE;
    const cJSON *usage = cJSON_GetObjectItemCaseSensitive(root, "usage");
    if (cJSON_IsObject(usage)) {
        fill_window(cJSON_GetObjectItemCaseSensitive(usage, "rolling"), &out->rolling);
        fill_window(cJSON_GetObjectItemCaseSensitive(usage, "weekly"), &out->weekly);
        fill_window(cJSON_GetObjectItemCaseSensitive(usage, "monthly"), &out->monthly);
        /* Require usable data, not merely a field name or an empty object. */
        if (out->rolling.status != USAGE_WIN_UNKNOWN ||
            out->weekly.status != USAGE_WIN_UNKNOWN ||
            out->monthly.status != USAGE_WIN_UNKNOWN)
            err = ESP_OK;
    }
    cJSON_Delete(root);
    return err;
}

/* Exported for fetch.c wipe helpers — keep in this TU to avoid a priv header for now. */
void plan_monitor_secure_zero(void *p, size_t n)
{
    secure_zero(p, n);
}
