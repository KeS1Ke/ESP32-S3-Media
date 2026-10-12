/* SD-card wifi.txt parser.
 * Format (UTF-8, LF or CRLF, optional BOM):
 *   # comment / ; comment / blank lines ignored
 *   ssid=MyNetwork
 *   password=secret          (alias: pass=, psk=; empty or absent = open network)
 * Keys are case-insensitive; whitespace around key and '=' is trimmed, and
 * surrounding whitespace of the value is trimmed unless the value is wrapped
 * in double quotes ("  spaced  ") -- quotes are then stripped verbatim.
 * Unknown keys are ignored. Last occurrence wins.
 * Never logs the password. */
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include "wifi_priv.h"

void wifi_secure_zero(void *p, size_t n)
{
    volatile unsigned char *v = (volatile unsigned char *)p;
    while (n--) *v++ = 0;
}

static int key_eq(const char *k, size_t kl, const char *lit)
{
    size_t n = strlen(lit);
    if (kl != n) return 0;
    for (size_t i = 0; i < n; i++)
        if (tolower((unsigned char)k[i]) != lit[i]) return 0;
    return 1;
}

static esp_err_t put(char *dst, size_t cap, const char *v, size_t vl)
{
    if (vl > cap) return ESP_ERR_INVALID_SIZE;
    memcpy(dst, v, vl);
    dst[vl] = '\0';
    return ESP_OK;
}

esp_err_t wifi_cfgfile_parse(const char *buf, size_t len,
                             char ssid[WIFI_SSID_MAX + 1], char pass[WIFI_PASS_MAX + 1])
{
    if (!buf || !ssid || !pass) return ESP_ERR_INVALID_ARG;
    ssid[0] = pass[0] = '\0';
    size_t i = 0;
    if (len >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB &&
        (unsigned char)buf[2] == 0xBF)
        i = 3;
    bool have_ssid = false;
    while (i < len) {
        size_t s = i;
        while (i < len && buf[i] != '\n') i++;
        size_t e = i;
        if (i < len) i++;                       /* skip LF */
        if (e > s && buf[e - 1] == '\r') e--;
        while (s < e && isspace((unsigned char)buf[s])) s++;
        if (s == e || buf[s] == '#' || buf[s] == ';') continue;
        const char *eq = memchr(buf + s, '=', e - s);
        if (!eq) continue;
        size_t ke = (size_t)(eq - buf);
        while (ke > s && isspace((unsigned char)buf[ke - 1])) ke--;
        size_t vs = (size_t)(eq - buf) + 1, ve = e;
        while (vs < ve && isspace((unsigned char)buf[vs])) vs++;
        while (ve > vs && isspace((unsigned char)buf[ve - 1])) ve--;
        if (ve - vs >= 2 && buf[vs] == '"' && buf[ve - 1] == '"') { vs++; ve--; }
        const char *k = buf + s; size_t kl = ke - s;
        esp_err_t err = ESP_OK;
        if (key_eq(k, kl, "ssid")) {
            err = put(ssid, WIFI_SSID_MAX, buf + vs, ve - vs);
            have_ssid = (err == ESP_OK && ve > vs);
        } else if (key_eq(k, kl, "password") || key_eq(k, kl, "pass") || key_eq(k, kl, "psk")) {
            err = put(pass, WIFI_PASS_MAX, buf + vs, ve - vs);
        }
        if (err != ESP_OK) { wifi_secure_zero(pass, WIFI_PASS_MAX + 1); return err; }
    }
    if (!have_ssid) { wifi_secure_zero(pass, WIFI_PASS_MAX + 1); return ESP_ERR_NOT_FOUND; }
    size_t pl = strlen(pass);
    /* WPA2 passphrase is 8..63 chars; 64 chars must be a hex PSK; 0 = open. */
    bool ok = (pl == 0) || (pl >= 8 && pl <= 63);
    if (pl == 64) {
        ok = true;
        for (size_t j = 0; j < 64; j++) if (!isxdigit((unsigned char)pass[j])) ok = false;
    }
    if (!ok) { wifi_secure_zero(pass, WIFI_PASS_MAX + 1); return ESP_ERR_INVALID_ARG; }
    return ESP_OK;
}

esp_err_t wifi_cfgfile_read(const char *path,
                            char ssid[WIFI_SSID_MAX + 1], char pass[WIFI_PASS_MAX + 1])
{
    FILE *f = fopen(path, "rb");
    if (!f) return ESP_ERR_NOT_FOUND;
    char buf[1024];                             /* file is tiny; larger is rejected */
    size_t n = fread(buf, 1, sizeof(buf), f);
    int extra = fgetc(f);
    fclose(f);
    esp_err_t err = (extra != EOF) ? ESP_ERR_INVALID_SIZE
                                   : wifi_cfgfile_parse(buf, n, ssid, pass);
    wifi_secure_zero(buf, sizeof(buf));
    return err;
}
