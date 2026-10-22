#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    REMOTE_INVALID, REMOTE_PLAY, REMOTE_PAUSE, REMOTE_NEXT, REMOTE_PREVIOUS,
    REMOTE_VOLUME, REMOTE_VOICE_ON, REMOTE_VOICE_OFF, REMOTE_CAPTURE,
    REMOTE_CAMERA_ON, REMOTE_CAMERA_OFF
} remote_command_t;
/* Small strict text protocol: exact allowlist; volume=0..100. */
remote_command_t remote_parse(const char *body, size_t length, int *value);
bool remote_equal(const char *left, const char *right, size_t length);
/* Validated basename -> supported media directory, NULL for unsafe/unsupported. */
const char *remote_upload_directory(const char *name);
