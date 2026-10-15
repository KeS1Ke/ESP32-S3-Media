#include "voice_pcm.h"
/* 63-tap Hamming-windowed sinc, cutoff 6500 Hz, Fs=44100 Hz, normalized DC.
   Filter before downsampling, then interpolate at exact 441:160 time steps.
   State survives I2S read boundaries and is zeroed for each listening session. */
static const float fir[VOICE_FIR_TAPS] = {
    -0.0003454667f, 0.0004120184f, 0.0009689392f, 0.0008218643f, -0.0001766213f,
    -0.0014654534f, -0.0018952536f, -0.0005893409f, 0.0019654829f, 0.0037312021f,
    0.0025305291f, -0.0017266318f, -0.0060464182f, -0.0061532824f, -0.0003132908f,
    0.0079825131f, 0.0115821446f, 0.0053785806f, -0.0080635720f, -0.0184142151f,
    -0.0148230343f, 0.0040628194f, 0.0257348104f, 0.0307394609f, 0.0080019451f,
    -0.0323049936f, -0.0597181038f, -0.0408318248f, 0.0368719313f, 0.1512961295f,
    0.2535501784f, 0.2944739069f, 0.2535501784f, 0.1512961295f, 0.0368719313f,
    -0.0408318248f, -0.0597181038f, -0.0323049936f, 0.0080019451f, 0.0307394609f,
    0.0257348104f, 0.0040628194f, -0.0148230343f, -0.0184142151f, -0.0080635720f,
    0.0053785806f, 0.0115821446f, 0.0079825131f, -0.0003132908f, -0.0061532824f,
    -0.0060464182f, -0.0017266318f, 0.0025305291f, 0.0037312021f, 0.0019654829f,
    -0.0005893409f, -0.0018952536f, -0.0014654534f, -0.0001766213f, 0.0008218643f,
    0.0009689392f, 0.0004120184f, -0.0003454667f
};
bool voice_pcm_push(voice_pcm_t *s, int16_t sample, int16_t *out)
{
    s->history[s->position] = sample;
    float filtered = 0;
    unsigned index = s->position;
    for (unsigned i = 0; i < VOICE_FIR_TAPS; ++i) {
        filtered += fir[i] * s->history[index];
        index = index ? index - 1 : VOICE_FIR_TAPS - 1;
    }
    s->position = (s->position + 1) % VOICE_FIR_TAPS;
    s->phase += 160;
    bool emitted = s->phase >= 441;
    if (emitted) {
        s->phase -= 441;
        float fraction = (160.0f - s->phase) / 160.0f;
        float value = s->previous + (filtered - s->previous) * fraction;
        if (value > 32767) value = 32767;
        if (value < -32768) value = -32768;
        *out = (int16_t)value;
    }
    s->previous = filtered;
    return emitted;
}
