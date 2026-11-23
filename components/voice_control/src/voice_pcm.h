#pragma once
#include <stdbool.h>
#include <stdint.h>
#define VOICE_FIR_TAPS 63
typedef struct {
    float history[VOICE_FIR_TAPS];
    unsigned position;
    unsigned phase;
    float previous;
} voice_pcm_t;
/* One MIC1/left sample at 44100 Hz; true yields one filtered 16000 Hz sample. */
bool voice_pcm_push(voice_pcm_t *s, int16_t sample, int16_t *out);
