#include "remote_reminder.h"
#include "notification_tone.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    const char *json = "{\"version\":1,\"type\":\"task.completed\",\"id\":\"task-1\",\"title\":\"修复完成\",\"message\":\"测试通过\",\"sound\":true}";
    remote_reminder_t item, out;
    assert(remote_reminder_parse(json, strlen(json), &item));
    assert(!strcmp(item.title, "修复完成") && item.sound);
    assert(remote_reminder_submit(&item) == REMINDER_ACCEPTED);
    assert(remote_reminder_submit(&item) == REMINDER_DUPLICATE);
    assert(remote_reminder_take(&out) && !strcmp(out.id, "task-1"));
    assert(!remote_reminder_take(&out));
    assert(remote_reminder_submit(&item) == REMINDER_DUPLICATE); /* after display */
    for (int i = 2; i <= 5; ++i) {
        snprintf(item.id, sizeof(item.id), "task-%d", i);
        assert(remote_reminder_submit(&item) == REMINDER_ACCEPTED);
    }
    strcpy(item.id, "full");
    assert(remote_reminder_submit(&item) == REMINDER_BUSY);
    for (int i = 2; i <= 5; ++i) {
        char id[20]; snprintf(id, sizeof(id), "task-%d", i);
        assert(remote_reminder_take(&out) && !strcmp(out.id, id));
    }
    assert(remote_reminder_submit(&item) == REMINDER_ACCEPTED); /* full must not record id */
    remote_reminder_clear();
    assert(!remote_reminder_take(&out));
    assert(remote_reminder_submit(&item) == REMINDER_ACCEPTED);
    remote_reminder_clear();
    const char *bad[] = {
        "{}", "null", "[]", "{\"version\":2}",
        "{\"version\":1,\"type\":\"other\",\"id\":\"a\",\"title\":\"t\",\"message\":\"m\",\"sound\":true}",
        "{\"version\":1,\"type\":\"task.completed\",\"id\":\"a\",\"title\":\"t\",\"message\":\"m\",\"sound\":1}",
        "{\"version\":1,\"type\":\"task.completed\",\"id\":\"\",\"title\":\"t\",\"message\":\"m\",\"sound\":true}",
        "{\"version\":1,\"type\":\"task.completed\",\"id\":\"a\",\"title\":\"t\\u0000hidden\",\"message\":\"m\",\"sound\":true}",
        "{\"version\":1,\"type\":\"task.completed\",\"id\":\"a\",\"title\":\"t\",\"message\":\"m\\n\",\"sound\":true}",
        "{\"version\":1,\"type\":\"task.completed\",\"id\":\"a/../b\",\"title\":\"t\",\"message\":\"m\",\"sound\":true}",
        "{\"version\":1,\"type\":\"task.completed\",\"id\":\"a\",\"title\":\"\xc0\x80\",\"message\":\"m\",\"sound\":true}",
    };
    for (unsigned i = 0; i < sizeof(bad)/sizeof(bad[0]); ++i)
        assert(!remote_reminder_parse(bad[i], strlen(bad[i]), &item));
    char long_json[1024], title[130]; memset(title, 'x', 129); title[129] = 0;
    snprintf(long_json, sizeof(long_json), "{\"version\":1,\"type\":\"task.completed\",\"id\":\"a\",\"title\":\"%s\",\"message\":\"m\",\"sound\":false}", title);
    assert(!remote_reminder_parse(long_json, strlen(long_json), &item));
    title[128] = 0;
    snprintf(long_json, sizeof(long_json), "{\"version\":1,\"type\":\"task.completed\",\"id\":\"a\",\"title\":\"%s\",\"message\":\"\",\"sound\":false}", title);
    assert(remote_reminder_parse(long_json, strlen(long_json), &item) && !item.sound);
    assert(!remote_reminder_parse(long_json, strlen(long_json) + 1, &item));

    notification_tone_t tone;
    notification_tone_start(&tone);
    int16_t pcm[512] = {0};
    notification_tone_mix(&tone, pcm, 256);
    bool audible = false;
    for (int i = 0; i < 512; i += 2) { assert(pcm[i] == pcm[i+1]); if (pcm[i]) audible = true; }
    assert(audible);
    /* Saturation protects full-scale music; tail leaves the original PCM alone. */
    for (int round = 0; round < 120; ++round) {
        for (int i = 0; i < 512; i += 2) { pcm[i] = INT16_MAX; pcm[i+1] = INT16_MIN; }
        notification_tone_mix(&tone, pcm, 256);
        for (int i = 0; i < 512; i += 2) { assert(pcm[i] > 27000 && pcm[i+1] < -27000); }
    }
    assert(!notification_tone_active(&tone));
    int16_t original[512]; memcpy(original, pcm, sizeof(pcm));
    notification_tone_mix(&tone, pcm, 256);
    assert(!memcmp(original, pcm, sizeof(pcm)));
    puts("reminder protocol, queue, deduplication and mixed chime passed");
    return 0;
}
