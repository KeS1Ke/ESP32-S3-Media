/* Pure-C helpers (no IDF deps beyond esp_err.h): host-testable.
 * Form parsing / URL decoding, constant-time compare, JSON escape, DNS reply builder. */
#include <string.h>
#include <stdio.h>
#include "wifi_priv.h"

void wifi_secure_zero(void *p, size_t n)
{
    volatile unsigned char *v = (volatile unsigned char *)p;
    while (n--) *v++ = 0;
}

bool wifi_ct_streq(const char *a, const char *b, size_t n)
{
    /* Compares exactly n bytes; both must be NUL-terminated at n. Time depends only on n. */
    unsigned char d = 0;
    size_t la = strnlen(a, n + 1), lb = strnlen(b, n + 1);
    for (size_t i = 0; i < n; i++)
        d |= (unsigned char)((i < la ? a[i] : 0) ^ (i < lb ? b[i] : 0));
    return d == 0 && la == n && lb == n;
}

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int wifi_urldecode(const char *in, size_t inlen, char *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; i < inlen; i++) {
        char c = in[i];
        if (c == '+') c = ' ';
        else if (c == '%') {
            if (i + 2 >= inlen) return -1;
            int h = hexv(in[i + 1]), l = hexv(in[i + 2]);
            if (h < 0 || l < 0) return -1;
            c = (char)(h << 4 | l);
            i += 2;
        }
        if (c == '\0') return -1;                    /* no embedded NULs */
        if (o + 1 >= cap) return -2;
        out[o++] = c;
    }
    if (cap == 0) return -2;
    out[o] = '\0';
    return (int)o;
}

int wifi_form_get(const char *body, size_t len, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key);
    size_t i = 0;
    while (i < len) {
        size_t s = i;
        while (i < len && body[i] != '&') i++;
        size_t e = i++;
        const char *eq = memchr(body + s, '=', e - s);
        size_t ke = eq ? (size_t)(eq - body) : e;
        if (ke - s == kl && !memcmp(body + s, key, kl)) {
            size_t vs = eq ? ke + 1 : e;
            return wifi_urldecode(body + vs, e - vs, out, cap);
        }
    }
    return -3;                                       /* missing */
}

size_t wifi_json_escape(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    if (!cap) return 0;
    for (; *in; in++) {
        unsigned char c = (unsigned char)*in;
        char tmp[8];
        const char *s = tmp;
        if (c == '"') s = "\\\"";
        else if (c == '\\') s = "\\\\";
        else if (c < 0x20 || c == 0x7f) snprintf(tmp, sizeof(tmp), "\\u%04x", c);
        else { tmp[0] = (char)c; tmp[1] = 0; }
        size_t l = strlen(s);
        if (o + l >= cap) break;
        memcpy(out + o, s, l);
        o += l;
    }
    out[o] = '\0';
    return o;
}

int wifi_dns_build_reply(const uint8_t *q, size_t qlen, uint8_t *out, size_t cap, uint32_t ip_be)
{
    if (qlen < 12 || qlen > 512) return -1;
    if (q[2] & 0x80) return -1;                      /* is a response */
    if ((q[2] >> 3) & 0x0f) return -1;               /* opcode != QUERY */
    if (q[4] != 0 || q[5] != 1) return -1;           /* exactly one question */
    size_t p = 12;
    while (p < qlen && q[p]) {
        if (q[p] & 0xc0) return -1;                  /* no compression in question */
        p += 1u + q[p];
    }
    if (p + 5 > qlen) return -1;                     /* root label + type + class */
    p++;
    uint16_t qtype = (uint16_t)(q[p] << 8 | q[p + 1]);
    uint16_t qclass = (uint16_t)(q[p + 2] << 8 | q[p + 3]);
    p += 4;
    bool answer = (qtype == 1 || qtype == 255) && qclass == 1;
    size_t need = p + (answer ? 16 : 0);
    if (need > cap) return -1;
    memcpy(out, q, p);
    out[2] = (uint8_t)(0x80 | (q[2] & 0x79) | 0x04); /* QR, keep opcode+RD, AA */
    out[3] = 0x00;                                   /* RA=0, RCODE=0 */
    out[6] = 0; out[7] = answer ? 1 : 0;             /* ANCOUNT */
    out[8] = out[9] = out[10] = out[11] = 0;         /* NS/AR (drop EDNS) */
    if (answer) {
        uint8_t *a = out + p;
        a[0] = 0xc0; a[1] = 0x0c;                    /* name -> question */
        a[2] = 0; a[3] = 1; a[4] = 0; a[5] = 1;      /* A, IN */
        a[6] = 0; a[7] = 0; a[8] = 0; a[9] = 60;     /* TTL 60 s */
        a[10] = 0; a[11] = 4;
        memcpy(a + 12, &ip_be, 4);                   /* already network order */
    }
    return (int)need;
}

void wifi_rand_token_hex(const uint8_t raw[16], char out[33])
{
    static const char hx[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) { out[2 * i] = hx[raw[i] >> 4]; out[2 * i + 1] = hx[raw[i] & 15]; }
    out[32] = '\0';
}

void wifi_rand_ap_pass(const uint8_t raw[8], char out[9])
{
    /* No 0/O/1/l/I. 54 symbols; modulo bias is irrelevant for a display password. */
    static const char cs[] = "23456789abcdefghijkmnopqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ";
    for (int i = 0; i < 8; i++) out[i] = cs[raw[i] % (sizeof(cs) - 1)];
    out[8] = '\0';
}
