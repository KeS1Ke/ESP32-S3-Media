/* Host unit test: feed simulator/fixtures/*.json into real opencode_go_parse_body.
 * Build: linked from build_sim.sh as test_opencode_parse (no LVGL, no network).
 * Usage: ./test_opencode_parse [fixtures_dir]
 */
#include "plan_monitor.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail;

static void expect(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        g_fail++;
    }
}

static int slurp(const char *path, char *buf, size_t cap, size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "cannot open %s\n", path);
        return -1;
    }
    size_t n = fread(buf, 1, cap - 1, f);
    int err = ferror(f);
    fclose(f);
    if (err) return -1;
    buf[n] = '\0';
    if (out_len) *out_len = n;
    return 0;
}

static void path_join(char *out, size_t cap, const char *dir, const char *name)
{
    snprintf(out, cap, "%s/%s", dir, name);
}

int main(int argc, char **argv)
{
    const char *dir = (argc > 1) ? argv[1] : "fixtures";
    char path[512];
    char body[4096];
    size_t len = 0;
    usage_snapshot_t snap;
    esp_err_t err;

    /* --- usage_ok.json --- */
    path_join(path, sizeof(path), dir, "usage_ok.json");
    expect(slurp(path, body, sizeof(body), &len) == 0, "read usage_ok.json");
    err = opencode_go_parse_body(body, len, &snap);
    expect(err == ESP_OK, "parse usage_ok → ESP_OK");
    expect(snap.rolling.status == USAGE_WIN_OK, "rolling status ok");
    expect(snap.rolling.percent == 42, "rolling percent 42");
    expect(strcmp(snap.rolling.resets_at, "2026-10-13T06:00:00.000Z") == 0,
           "rolling resetsAt");
    expect(snap.weekly.percent == 58, "weekly percent 58");
    expect(snap.monthly.percent == 31, "monthly percent 31");

    /* --- usage_rate_limited.json --- */
    path_join(path, sizeof(path), dir, "usage_rate_limited.json");
    expect(slurp(path, body, sizeof(body), &len) == 0, "read usage_rate_limited.json");
    err = opencode_go_parse_body(body, len, &snap);
    expect(err == ESP_OK, "parse rate_limited → ESP_OK");
    expect(snap.rolling.status == USAGE_WIN_RATE_LIMITED, "rolling rate-limited");
    expect(snap.rolling.percent == 100, "rolling percent 100");
    expect(snap.weekly.status == USAGE_WIN_OK, "weekly still ok");

    /* --- usage_partial.json (only rolling) --- */
    path_join(path, sizeof(path), dir, "usage_partial.json");
    expect(slurp(path, body, sizeof(body), &len) == 0, "read usage_partial.json");
    err = opencode_go_parse_body(body, len, &snap);
    expect(err == ESP_OK, "parse partial → ESP_OK");
    expect(snap.rolling.percent == 15, "partial rolling 15");
    expect(snap.weekly.percent == 0, "partial weekly default 0");

    /* --- usage_malformed.json --- */
    path_join(path, sizeof(path), dir, "usage_malformed.json");
    expect(slurp(path, body, sizeof(body), &len) == 0, "read usage_malformed.json");
    err = opencode_go_parse_body(body, len, &snap);
    expect(err == ESP_ERR_INVALID_RESPONSE, "malformed → INVALID_RESPONSE");

    /* --- arg checks --- */
    const char *invalid[] = {"{\"usage\":{\"rolling\":null}}",
                            "{\"usage\":{\"rolling\":123}}",
                            "{\"usage\":{\"rolling\":{}}}",
                            "{\"usage\":{\"rolling\":{\"status\":\"ok\",\"percent\":\"bad\"}}}"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
        expect(opencode_go_parse_body(invalid[i], strlen(invalid[i]), &snap) == ESP_ERR_INVALID_RESPONSE,
               "non-object/empty/invalid windows must fail");
    expect(opencode_go_parse_body(NULL, 0, &snap) == ESP_ERR_INVALID_ARG, "null json");
    expect(opencode_go_parse_body("{}", 2, NULL) == ESP_ERR_INVALID_ARG, "null out");

    if (g_fail) {
        fprintf(stderr, "test_opencode_parse: %d failure(s)\n", g_fail);
        return 1;
    }
    printf("test_opencode_parse: PASS\n");
    return 0;
}
