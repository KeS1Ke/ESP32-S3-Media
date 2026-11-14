#include "notification_tone.h"
#include <limits.h>

#define TONE_RATE 44100U
#define TONE_FRAMES (TONE_RATE * 3U / 5U)
static const int16_t sine[32] = {
    0, 6393, 12539, 18204, 23170, 27245, 30273, 32137,
    32767, 32137, 30273, 27245, 23170, 18204, 12539, 6393,
    0, -6393, -12539, -18204, -23170, -27245, -30273, -32137,
    -32767, -32137, -30273, -27245, -23170, -18204, -12539, -6393,
};

void notification_tone_start(notification_tone_t *tone) { tone->frame = tone->phase = 0; }
bool notification_tone_active(const notification_tone_t *tone) { return tone->frame < TONE_FRAMES; }

static int16_t tone_saturate(int sample)
{
    return sample > INT16_MAX ? INT16_MAX : sample < INT16_MIN ? INT16_MIN : (int16_t)sample;
}

void notification_tone_mix(notification_tone_t *tone, int16_t *pcm, size_t frames)
{
    for (size_t i = 0; i < frames && notification_tone_active(tone); ++i, ++tone->frame) {
        /* Two rising notes, with a silent 60 ms gap and short ramps at each edge. */
        uint32_t f = tone->frame, start = 0, end = TONE_RATE / 5U, frequency = 880;
        if (f >= end && f < TONE_RATE * 26U / 100U) continue;
        if (f >= end) { start = TONE_RATE * 26U / 100U; end = TONE_FRAMES; frequency = 1175; }
        uint32_t envelope = f - start < 256U ? f - start : 256U;
        if (end - f < 1024U) envelope = envelope * (end - f) / 1024U;
        int sample = (int)((int32_t)sine[tone->phase >> 27] * 4800 / 32768) * (int)envelope / 256;
        tone->phase += (uint32_t)(((uint64_t)frequency << 32) / TONE_RATE);
        pcm[i * 2] = tone_saturate((int)pcm[i * 2] + sample);
        pcm[i * 2 + 1] = tone_saturate((int)pcm[i * 2 + 1] + sample);
    }
}
