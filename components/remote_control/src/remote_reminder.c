#include "remote_reminder.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include <string.h>

#define REMINDER_SLOTS 4
#define REMINDER_IDS 16
static portMUX_TYPE reminder_lock = portMUX_INITIALIZER_UNLOCKED;
static remote_reminder_t items[REMINDER_SLOTS];
static char ids[REMINDER_IDS][65];
static unsigned head, count, next_id;

static bool reminder_text(cJSON *json, const char *name, char *out, size_t capacity, bool required)
{
    cJSON *value = cJSON_GetObjectItemCaseSensitive(json, name);
    if (!cJSON_IsString(value)) return false;
    size_t length = strlen(value->valuestring);
    if (length >= capacity || (required && !length)) return false;
    /* Require valid UTF-8, rejecting control bytes, overlong forms and surrogates. */
    const unsigned char *p = (const unsigned char *)value->valuestring;
    for (size_t i = 0; i < length;) {
        unsigned a = p[i++], need = 0, code = a, min = 0;
        if (a < 0x20 || a == 0x7f) return false;
        if (a < 0x80) continue;
        if (a >= 0xc2 && a <= 0xdf) { need = 1; code = a & 31; min = 0x80; }
        else if (a >= 0xe0 && a <= 0xef) { need = 2; code = a & 15; min = 0x800; }
        else if (a >= 0xf0 && a <= 0xf4) { need = 3; code = a & 7; min = 0x10000; }
        else return false;
        if (i + need > length) return false;
        while (need--) { if ((p[i] & 0xc0) != 0x80) return false; code = (code << 6) | (p[i++] & 63); }
        if (code < min || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return false;
    }
    memcpy(out, value->valuestring, length + 1);
    return true;
}

bool remote_reminder_parse(const char *body, size_t length, remote_reminder_t *out)
{
    memset(out, 0, sizeof(*out));
    /* cJSON strings cannot represent embedded NUL: reject before parsing. */
    if (!body || !length || length >= 1024 || strlen(body) != length || strstr(body, "\\u0000")) return false;
    cJSON *json = cJSON_ParseWithOpts(body, NULL, true);
    cJSON *version = cJSON_GetObjectItemCaseSensitive(json, "version");
    cJSON *type = cJSON_GetObjectItemCaseSensitive(json, "type");
    cJSON *sound = cJSON_GetObjectItemCaseSensitive(json, "sound");
    bool ok = cJSON_IsObject(json) && cJSON_IsNumber(version) && version->valuedouble == 1 &&
        cJSON_IsString(type) && !strcmp(type->valuestring, "task.completed") && cJSON_IsBool(sound) &&
        reminder_text(json, "id", out->id, sizeof(out->id), true) &&
        reminder_text(json, "title", out->title, sizeof(out->title), true) &&
        reminder_text(json, "message", out->message, sizeof(out->message), false);
    if (ok) {
        for (const char *p = out->id; *p; ++p) {
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                (*p >= '0' && *p <= '9') || *p == '-' || *p == '_')) { ok = false; break; }
        }
        out->sound = cJSON_IsTrue(sound);
    }
    cJSON_Delete(json);
    return ok;
}

reminder_result_t remote_reminder_submit(const remote_reminder_t *item)
{
    reminder_result_t result = REMINDER_ACCEPTED;
    portENTER_CRITICAL(&reminder_lock);
    for (unsigned i = 0; i < REMINDER_IDS; ++i) {
        if (!strcmp(ids[i], item->id)) { result = REMINDER_DUPLICATE; break; }
    }
    if (result == REMINDER_ACCEPTED) {
        if (count == REMINDER_SLOTS) result = REMINDER_BUSY;
        else {
            items[(head + count++) % REMINDER_SLOTS] = *item;
            strcpy(ids[next_id], item->id);
            next_id = (next_id + 1) % REMINDER_IDS;
        }
    }
    portEXIT_CRITICAL(&reminder_lock);
    return result;
}

bool remote_reminder_take(remote_reminder_t *out)
{
    portENTER_CRITICAL(&reminder_lock);
    bool available = count > 0;
    if (available) {
        *out = items[head];
        memset(&items[head], 0, sizeof(items[head]));
        head = (head + 1) % REMINDER_SLOTS;
        --count;
    }
    portEXIT_CRITICAL(&reminder_lock);
    return available;
}

void remote_reminder_clear(void)
{
    portENTER_CRITICAL(&reminder_lock);
    memset(items, 0, sizeof(items));
    memset(ids, 0, sizeof(ids));
    head = count = next_id = 0;
    portEXIT_CRITICAL(&reminder_lock);
}
