#include "remote_protocol.h"
#include <string.h>
#include <strings.h>

const char *remote_upload_directory(const char *name)
{
    if (!name || !*name || name[0] == '.' || strlen(name) > 96) return NULL;
    size_t len = strlen(name);
    if (name[len - 1] == '.' || name[len - 1] == ' ') return NULL;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (*p < 32 || *p == 127 || strchr("/\\:*?\"<>|", *p)) return NULL;
    const char *ext = strrchr(name, '.');
    if (!ext) return NULL;
    if (!strcasecmp(ext, ".mp3") || !strcasecmp(ext, ".wav") || !strcasecmp(ext, ".flac")) return "/sdcard/MUSIC";
    if (!strcasecmp(ext, ".jpg") || !strcasecmp(ext, ".jpeg") || !strcasecmp(ext, ".png") || !strcasecmp(ext, ".bmp")) return "/sdcard/PICTURE";
    if (!strcasecmp(ext, ".avi")) return "/sdcard/VIDEO";
    return NULL;
}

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
        {"voice_off", REMOTE_VOICE_OFF}, {"capture", REMOTE_CAPTURE},
        {"camera_on", REMOTE_CAMERA_ON}, {"camera_off", REMOTE_CAMERA_OFF}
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
