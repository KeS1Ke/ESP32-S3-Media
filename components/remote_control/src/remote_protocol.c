#include "remote_protocol.h"
#include <string.h>

bool remote_equal(const char *left, const char *right, size_t length)
{
    unsigned difference = 0;
    for (size_t i = 0; i < length; ++i) difference |= (unsigned char)left[i] ^ (unsigned char)right[i];
    return difference == 0;
}

remote_command_t remote_parse(const char *body, size_t length, int *value)
{
    static const struct { const char *text; remote_command_t command; } allowed[] = {
        {"play", REMOTE_PLAY}, {"pause", REMOTE_PAUSE}, {"next", REMOTE_NEXT},
        {"previous", REMOTE_PREVIOUS}, {"voice_on", REMOTE_VOICE_ON},
        {"voice_off", REMOTE_VOICE_OFF}, {"capture", REMOTE_CAPTURE}
    };
    if (!body || !value) return REMOTE_INVALID;
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        if (length == strlen(allowed[i].text) && memcmp(body, allowed[i].text, length) == 0)
            return allowed[i].command;
    }
    if (length < 8 || length > 10 || memcmp(body, "volume=", 7) != 0) return REMOTE_INVALID;
    int volume = 0;
    for (size_t i = 7; i < length; ++i) {
        if (body[i] < '0' || body[i] > '9') return REMOTE_INVALID;
        volume = volume * 10 + body[i] - '0';
    }
    if (volume > 100) return REMOTE_INVALID;
    *value = volume;
    return REMOTE_VOLUME;
}
