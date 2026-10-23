#include "voice_pcm.h"
#include "voice_policy.h"
#include "voice_model.h"
#include "media_command_queue.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static double tone(double hz)
{
    voice_pcm_t s = {0};
    double energy = 0;
    int emitted = 0;
    for (int i = 0; i < 44100; ++i) {
        int16_t out;
        int16_t in = (int16_t)(10000 * sin(6.283185307179586 * hz * i / 44100));
        if (voice_pcm_push(&s, in, &out)) {
            if (emitted > 100) energy += (double)out * out;
            ++emitted;
        }
    }
    assert(emitted == 16000);
    return sqrt(energy / (emitted - 101));
}

static void pcm(void)
{
    voice_pcm_t s = {0};
    int n = 0;
    for (int i = 0; i < 44100; ++i) {
        int16_t out = 123;
        if (voice_pcm_push(&s, 0, &out)) { ++n; assert(out == 0); }
    }
    assert(n == 16000);
    memset(&s, 0, sizeof(s));
    for (int i = 0; i < 44100; ++i) {
        int16_t out;
        if (voice_pcm_push(&s, 10000, &out) && i > 100) assert(out >= 9998 && out <= 10001);
    }
    double speech = tone(1000), alias = tone(12000);
    assert(speech > 6500 && speech < 7500);
    assert(alias < speech * 0.01); /* >40 dB anti-alias attenuation */
    printf("PASS resampling: 44100 -> 16000, DC/silence, 1kHz %.1f / 12kHz %.1f RMS\n", speech, alias);
}

static void put32(uint8_t *p, unsigned n)
{
    for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(n >> (i * 8));
}

static void model_directory(void)
{
    uint8_t image[128] = {0};
    put32(image, 1);
    memcpy(image + 4, "mn6_cn", 7);
    put32(image + 36, 1);
    memcpy(image + 40, "weights", 8);
    put32(image + 72, 80);
    put32(image + 76, 48);
    assert(voice_model_valid(image, sizeof(image)));
    for (size_t len = 0; len < sizeof(image); ++len) assert(!voice_model_valid(image, len));
    put32(image + 72, 0); assert(!voice_model_valid(image, sizeof(image)));
    put32(image + 72, 80); put32(image + 76, 0xffffffffu);
    assert(!voice_model_valid(image, sizeof(image)));
    memset(image, 0xff, sizeof(image)); assert(!voice_model_valid(image, sizeof(image)));
    assert(!voice_model_valid(NULL, 0));
    puts("PASS erased/truncated/overlapping/overflowing model directory rejected");
}

static void policy(void)
{
    for (int id = 1; id <= 4; ++id) assert(voice_candidate_valid(id, .9f, 0, -1));
    assert(!voice_candidate_valid(0, 1, 0, -1));
    assert(!voice_candidate_valid(5, 1, 0, -1));
    assert(!voice_candidate_valid(1, VOICE_MIN_PROBABILITY - .01f, 0, -1));
    assert(!voice_candidate_valid(1, NAN, 0, -1));
    assert(!voice_candidate_valid(1, INFINITY, 0, -1));
    assert(!voice_candidate_valid(1, .9f, 1200099, 100));
    assert(voice_candidate_valid(1, .9f, 1200100, 100));
    assert(!voice_candidate_valid(1, .9f, 99, 100));
    puts("PASS command allowlist, confidence and cooldown boundaries");
}

static void explicit_fifo(void)
{
    media_command_queue_t q;
    media_command_queue_init(&q);
    media_command_t cmd;
    assert(media_command_queue_push(&q, (media_command_t){.kind = MEDIA_COMMAND_AUDIO_PLAY}));
    assert(media_command_queue_push(&q, (media_command_t){.kind = MEDIA_COMMAND_VIEW_NEXT}));
    assert(media_command_queue_push(&q, (media_command_t){.kind = MEDIA_COMMAND_AUDIO_PAUSE}));
    media_command_queue_discard_stale_view(&q, 2);
    assert(media_command_queue_pop(&q, &cmd) && cmd.kind == MEDIA_COMMAND_AUDIO_PLAY);
    assert(media_command_queue_pop(&q, &cmd) && cmd.kind == MEDIA_COMMAND_AUDIO_PAUSE);
    assert(!media_command_queue_pop(&q, &cmd));
    puts("PASS play/pause remain ordered across page changes");
}

int main(void)
{
    pcm(); policy(); model_directory(); explicit_fifo();
    return 0;
}
