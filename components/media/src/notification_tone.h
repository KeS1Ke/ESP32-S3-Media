#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { uint32_t frame, phase; } notification_tone_t;
void notification_tone_start(notification_tone_t *tone);
bool notification_tone_active(const notification_tone_t *tone);
/* Fixed 44.1 kHz stereo output. Add with saturation, leaving existing PCM intact
   after the tone ends. No decoder, SD file, resampler or extra I2S owner. */
void notification_tone_mix(notification_tone_t *tone, int16_t *pcm, size_t frames);
