/* Linux audio stub: same audio_hw_* contract as host_audio.c / audio_out.c, but
   no waveOut / ALSA. Accepts PCM and drops it so the media task and UI keep
   running for screenshots. Replace with a real backend later if needed. */
#include "media_internal.h"
#include "host_sim.h"

#include <stdbool.h>
#include <stdint.h>

static bool s_ready;
static int s_volume = 25;
static bool s_active = true;

bool audio_hw_init(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t aw)
{
    (void)bus;
    (void)aw;
    s_ready = true;
    s_active = true;
    return true;
}

bool audio_hw_ok(void) { return s_ready; }

void audio_hw_set_volume(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    s_volume = percent;
}

void audio_hw_reset_stream(void) {}

void audio_hw_flush_output(void) {}

void audio_hw_set_active(bool on) { s_active = on; }

bool audio_hw_write(const int16_t *pcm, int frames, int channels, int sample_hz)
{
    (void)pcm;
    (void)frames;
    (void)channels;
    (void)sample_hz;
    (void)s_volume;
    (void)s_active;
    return s_ready;
}

void host_audio_shutdown(void) { s_ready = false; }
