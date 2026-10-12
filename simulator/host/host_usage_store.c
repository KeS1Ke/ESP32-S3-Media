/* host_usage_store.c — in-RAM usage_store_* for the Linux/Windows simulator.
 *
 * Complements host_plan_monitor.c (fake HTTPS fetch). Device NVS lives in
 * components/plan_monitor/src/usage_store.c and is not compiled into the sim.
 *
 * Env (optional, never logged as secret):
 *   BOX3_SIM_USAGE_KEY=<fake key>   seed on first usage_store_init()
 *     Well-known fakes from host_plan_monitor: "test-key", "test-key-auth",
 *     "test-key-forbidden". SoftAP Set key is still TODO on the Usage page.
 *
 * Never log full API keys.
 */
#include "plan_monitor.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef HOST_PLAN_SLOTS
#define HOST_PLAN_SLOTS 4
#endif

typedef struct {
    char plan_id[32];
    char key[USAGE_API_KEY_MAX + 1];
    usage_snapshot_t cache;
    int64_t fetched_unix;
    bool has_key;
    bool has_cache;
} host_plan_slot_t;

static host_plan_slot_t s_slots[HOST_PLAN_SLOTS];
static bool s_ready;

static host_plan_slot_t *slot_find(const char *plan_id, bool create)
{
    if (!plan_id || !plan_id[0]) return NULL;
    for (int i = 0; i < HOST_PLAN_SLOTS; ++i) {
        if (s_slots[i].plan_id[0] && strcmp(s_slots[i].plan_id, plan_id) == 0)
            return &s_slots[i];
    }
    if (!create) return NULL;
    for (int i = 0; i < HOST_PLAN_SLOTS; ++i) {
        if (!s_slots[i].plan_id[0]) {
            snprintf(s_slots[i].plan_id, sizeof(s_slots[i].plan_id), "%s", plan_id);
            return &s_slots[i];
        }
    }
    return NULL;
}

static void seed_from_env(void)
{
    const char *env = getenv("BOX3_SIM_USAGE_KEY");
    if (!env || !env[0]) return;
    size_t len = strlen(env);
    if (len < USAGE_API_KEY_MIN || len > USAGE_API_KEY_MAX) {
        fprintf(stderr, "host_usage_store: BOX3_SIM_USAGE_KEY length invalid (not stored)\n");
        return;
    }
    host_plan_slot_t *s = slot_find(PLAN_ID_OPENCODE_GO, true);
    if (!s) return;
    memcpy(s->key, env, len);
    s->key[len] = '\0';
    s->has_key = true;
    /* Log length only — never the secret. */
    fprintf(stderr, "host_usage_store: plan=%s key seeded from env (len=%u)\n",
            PLAN_ID_OPENCODE_GO, (unsigned)len);
}

esp_err_t usage_store_init(void)
{
    if (s_ready) return ESP_OK;
    memset(s_slots, 0, sizeof(s_slots));
    s_ready = true;
    seed_from_env();
    return ESP_OK;
}

bool usage_store_has_key(const char *plan_id)
{
    if (usage_store_init() != ESP_OK) return false;
    host_plan_slot_t *s = slot_find(plan_id, false);
    return s && s->has_key && s->key[0] != '\0';
}

esp_err_t usage_store_get_key(const char *plan_id, char *out, size_t cap)
{
    if (!out || cap == 0) return ESP_ERR_INVALID_ARG;
    out[0] = '\0';
    if (usage_store_init() != ESP_OK) return ESP_FAIL;

    host_plan_slot_t *s = slot_find(plan_id, false);
    if (!s || !s->has_key || !s->key[0]) return ESP_ERR_NOT_FOUND;

    snprintf(out, cap, "%s", s->key);
    fprintf(stderr, "host_usage_store: plan=%s key loaded (len=%u)\n",
            plan_id, (unsigned)strlen(out));
    return ESP_OK;
}

esp_err_t usage_store_set_key(const char *plan_id, const char *key, size_t len)
{
    if (!key) return ESP_ERR_INVALID_ARG;
    if (len < USAGE_API_KEY_MIN || len > USAGE_API_KEY_MAX) return ESP_ERR_INVALID_SIZE;
    if (memchr(key, '\0', len)) return ESP_ERR_INVALID_ARG;
    if (usage_store_init() != ESP_OK) return ESP_FAIL;

    host_plan_slot_t *s = slot_find(plan_id, true);
    if (!s) return ESP_ERR_NO_MEM;

    memcpy(s->key, key, len);
    s->key[len] = '\0';
    s->has_key = true;
    fprintf(stderr, "host_usage_store: plan=%s key stored (len=%u)\n",
            plan_id, (unsigned)len);
    return ESP_OK;
}

esp_err_t usage_store_clear_key(const char *plan_id)
{
    if (usage_store_init() != ESP_OK) return ESP_FAIL;
    host_plan_slot_t *s = slot_find(plan_id, false);
    if (!s) return ESP_OK;

    plan_monitor_secure_zero(s->key, sizeof(s->key));
    s->has_key = false;
    s->has_cache = false;
    memset(&s->cache, 0, sizeof(s->cache));
    s->fetched_unix = 0;
    fprintf(stderr, "host_usage_store: plan=%s key cleared\n", plan_id);
    return ESP_OK;
}

void usage_store_mask_key(const char *key, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (cap < 2) return;

    static const char bullets[] = "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2";
    const size_t blen = sizeof(bullets) - 1;

    size_t klen = (key && key[0]) ? strlen(key) : 0;
    if (klen >= 4 && cap > blen + 4) {
        memcpy(out, bullets, blen);
        memcpy(out + blen, key + (klen - 4), 4);
        out[blen + 4] = '\0';
    } else if (cap > blen) {
        memcpy(out, bullets, blen);
        out[blen] = '\0';
    } else {
        const char *fb = "****";
        size_t n = (cap - 1 < 4) ? (cap - 1) : 4;
        memcpy(out, fb, n);
        out[n] = '\0';
    }
}

esp_err_t usage_store_save_cache(const char *plan_id, const usage_snapshot_t *snap,
                                 int64_t fetched_unix)
{
    if (!snap) return ESP_ERR_INVALID_ARG;
    if (usage_store_init() != ESP_OK) return ESP_FAIL;

    host_plan_slot_t *s = slot_find(plan_id, true);
    if (!s) return ESP_ERR_NO_MEM;

    s->cache = *snap;
    s->fetched_unix = fetched_unix;
    s->has_cache = true;
    fprintf(stderr, "host_usage_store: plan=%s cache saved rolling=%d weekly=%d monthly=%d\n",
            plan_id, snap->rolling.percent, snap->weekly.percent, snap->monthly.percent);
    return ESP_OK;
}

esp_err_t usage_store_load_cache(const char *plan_id, usage_snapshot_t *out,
                                 int64_t *fetched_unix)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (fetched_unix) *fetched_unix = 0;
    if (usage_store_init() != ESP_OK) return ESP_FAIL;

    host_plan_slot_t *s = slot_find(plan_id, false);
    if (!s || !s->has_cache) return ESP_ERR_NOT_FOUND;

    *out = s->cache;
    if (fetched_unix) *fetched_unix = s->fetched_unix;
    return ESP_OK;
}

esp_err_t usage_store_clear_cache(const char *plan_id)
{
    if (usage_store_init() != ESP_OK) return ESP_FAIL;
    host_plan_slot_t *s = slot_find(plan_id, false);
    if (!s) return ESP_OK;
    s->has_cache = false;
    memset(&s->cache, 0, sizeof(s->cache));
    s->fetched_unix = 0;
    return ESP_OK;
}
