/* host_plan_monitor.c — OpenCode Go usage stub for the Linux/Windows simulator.
 *
 * Replaces the real HTTPS opencode_go_fetch (no network, no production keys).
 * Loads JSON fixtures from simulator/fixtures/ and runs the real
 * opencode_go_parse_body. Fake keys only: "test-key", "test-key-auth",
 * "test-key-forbidden", or empty → NO_KEY.
 *
 * Env:
 *   BOX3_SIM_USAGE=ok|rate_limited|partial|auth|forbidden|nokey
 *   BOX3_SIM_USAGE_JSON=<path>   override fixture file (ok path only)
 *
 * UI (when PAGE_USAGE lands): get key from usage_store (or pass "test-key"),
 * then call opencode_go_fetch() — same signature as on device.
 */
#include "plan_monitor.h"
#include "host_sim.h"
#include "host_os.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef HOST_PATH_MAX
#ifdef _WIN32
#define HOST_PATH_MAX 260
#else
#define HOST_PATH_MAX 4096
#endif
#endif

static void set_result(opencode_go_result_t *result, opencode_go_result_t v)
{
    if (result) *result = v;
}

static int read_file(const char *path, char *buf, size_t cap, size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap - 1, f);
    int err = ferror(f);
    fclose(f);
    if (err) return -1;
    buf[n] = '\0';
    if (out_len) *out_len = n;
    return 0;
}

/* Resolve fixtures/<name> under the simulator dir (host_sim_dir). */
static int fixture_path(const char *name, char *out, size_t cap)
{
    const char *dir = host_sim_dir();
    if (!dir || !dir[0]) dir = ".";
    int n = snprintf(out, cap, "%s/fixtures/%s", dir, name);
    if (n <= 0 || (size_t)n >= cap) return -1;
    return 0;
}

static esp_err_t load_and_parse(const char *path, usage_snapshot_t *out,
                                opencode_go_result_t *result)
{
    char body[4096];
    size_t len = 0;
    if (read_file(path, body, sizeof(body), &len) != 0) {
        fprintf(stderr, "host_plan_monitor: cannot read fixture %s\n", path);
        set_result(result, OPENCODE_GO_HTTP);
        return ESP_ERR_NOT_FOUND;
    }
    esp_err_t err = opencode_go_parse_body(body, len, out);
    /* Fixture bodies are fake; still wipe the buffer out of habit. */
    plan_monitor_secure_zero(body, sizeof(body));
    if (err != ESP_OK) {
        set_result(result, OPENCODE_GO_PARSE);
        return err;
    }
    set_result(result, OPENCODE_GO_OK);
    fprintf(stderr, "host_plan_monitor: plan=opencode_go fetch ok rolling=%d weekly=%d monthly=%d (fixture)\n",
            out->rolling.percent, out->weekly.percent, out->monthly.percent);
    return ESP_OK;
}

esp_err_t opencode_go_fetch(const char *api_key, usage_snapshot_t *out,
                            int timeout_ms, opencode_go_result_t *result)
{
    (void)timeout_ms;
    if (result) *result = OPENCODE_GO_HTTP;
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));

    /* Acceptance tests can model a slow network without making HTTP calls. */
    const char *delay = getenv("BOX3_SIM_USAGE_DELAY_MS");
    long ms = delay ? strtol(delay, NULL, 10) : 0;
    if (ms > 0 && ms <= 30000) Sleep((DWORD)ms);

    const char *mode = getenv("BOX3_SIM_USAGE");
    if (!mode) mode = "";

    /* Explicit modes that do not need a key. */
    if (strcmp(mode, "nokey") == 0) {
        set_result(result, OPENCODE_GO_NO_KEY);
        return ESP_ERR_INVALID_STATE;
    }
    if (strcmp(mode, "auth") == 0) {
        set_result(result, OPENCODE_GO_AUTH);
        return ESP_ERR_INVALID_STATE;
    }
    if (strcmp(mode, "forbidden") == 0) {
        set_result(result, OPENCODE_GO_FORBIDDEN);
        return ESP_FAIL;
    }

    if (!api_key || api_key[0] == '\0') {
        set_result(result, OPENCODE_GO_NO_KEY);
        return ESP_ERR_INVALID_STATE;
    }

    /* Never log api_key. Map well-known fake keys to outcomes. */
    if (strcmp(api_key, "test-key-auth") == 0) {
        set_result(result, OPENCODE_GO_AUTH);
        return ESP_ERR_INVALID_STATE;
    }
    if (strcmp(api_key, "test-key-forbidden") == 0) {
        set_result(result, OPENCODE_GO_FORBIDDEN);
        return ESP_FAIL;
    }

    char path[HOST_PATH_MAX];
    const char *override = getenv("BOX3_SIM_USAGE_JSON");
    if (override && override[0]) {
        snprintf(path, sizeof(path), "%s", override);
    } else {
        const char *fname = "usage_ok.json";
        if (strcmp(mode, "rate_limited") == 0)
            fname = "usage_rate_limited.json";
        else if (strcmp(mode, "partial") == 0)
            fname = "usage_partial.json";
        /* mode "ok" or empty → usage_ok.json; any other non-empty key also ok */
        if (fixture_path(fname, path, sizeof(path)) != 0) {
            set_result(result, OPENCODE_GO_HTTP);
            return ESP_FAIL;
        }
    }

    return load_and_parse(path, out, result);
}

void host_plan_monitor_dump_status(void)
{
    plan_monitor_info_t info;
    plan_monitor_info(&info);
    char path[HOST_PATH_MAX];
    snprintf(path, sizeof(path), "%s/usage_status.json", host_sim_dir());
    FILE *file = fopen(path, "w");
    if (!file) return;
    fprintf(file, "{\"seq\":%u,\"busy\":%s,\"has_key\":%s,\"has_snapshot\":%s,"
                  "\"result\":%d,\"rolling\":%d,\"weekly\":%d,\"monthly\":%d}\n",
            info.seq, info.busy ? "true" : "false", info.has_key ? "true" : "false",
            info.has_snapshot ? "true" : "false", (int)info.result,
            info.snapshot.rolling.percent, info.snapshot.weekly.percent, info.snapshot.monthly.percent);
    fclose(file);
}
