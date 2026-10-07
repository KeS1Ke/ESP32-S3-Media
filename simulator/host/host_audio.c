/* host_audio.c — the board's speaker on the host: this file stands in for
   audio_out.c (ES8311 codec + I2S + NS4150B PA).

   The contract is media_internal.h's audio_hw_*: init / ok, volume, resampler
   reset, flush, pause, and write(pcm, frames, channels, hz). audio_out.c meets it
   with a 64 KB PCM ring that a dedicated task drains into the I2S DMA as
   MEDIA_OUT_HZ stereo 16-bit. This file meets the same contract with waveOut: the
   machine's default output device is the DAC, a digital gain is the amplifier, and
   the driver's buffer queue replaces the DMA ring. The producer side (resampling,
   interleave, blocking when the ring is full) follows audio_out.c line for line, so
   the back-pressure the media task feels is the one the board gives it.

   Deliberately NOT done, because "wire the simulated speaker to the PC speakers"
   must not mean "change the PC's audio setup": no waveOutSetVolume(), no mixer API,
   no endpoint property, no exclusive mode, no driver or service. The machine's own
   volume and mute state stay exactly as the user left them; the simulator's volume
   slider only scales the samples this process hands to the driver, and the device is
   opened in shared mode, so Windows mixes and resamples it like any other
   application.

   The four things a sound card cannot reproduce by itself -- the codec's dB volume
   curve, the PA's noise floor and its power-up thump, the DAC's own clock error, and
   audio_out.c's DMA drain/starvation model -- are modelled here behind environment
   switches, all off by default. See "board model (opt in)" below and README.md: every
   level among them is a placeholder until it is measured on real hardware, and the log
   says which of them are on. */
#include "media_internal.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* waveOut lives in winmm; sim_main.c already links it for timeBeginPeriod. */
#pragma comment(lib, "winmm.lib")

#include "esp_log.h"

static const char *TAG = "box3_audio";

/* Mirrors of audio_out.c's constants, so the buffering here is the board's rather
   than a number picked for the host. */
#define AUDIO_MIN_HZ 8000
#define AUDIO_MAX_HZ 96000
#define AUDIO_RING_BYTES (64 * 1024) /* AUDIO_RING_BYTES = 371 ms at 44.1 kHz stereo */
#define DEV_BUFS 8                   /* the board's DMA model: 8 x 512 frames ... */
#define DEV_BUF_BYTES (512 * 4)      /* ... = 93 ms of device queue */
/* The board waits 250 ms for room in its PCM ring (xStreamBufferSend in pcm_push).
   The host needs a wider bound: waveOutWrite on this machine's endpoint blocks for
   295-334 ms on the first write after playback starts or resumes (measured, and
   reported as "waveOutWrite blocked ... ms" when it happens), so 250 ms would time
   out and drop the beginning of a track every time. 1 s still bounds the media
   task's worst-case stall, which is what the board's value is for. */
#define PUSH_TIMEOUT_MS 1000
#define POP_TIMEOUT_MS 50            /* xStreamBufferReceive timeout in the out task */

/* ---- ring: producer is the media task, consumer is the feeder thread ---- */
static uint8_t s_ring[AUDIO_RING_BYTES];
static size_t s_ring_used;
static size_t s_ring_head;
static size_t s_ring_tail;
static CRITICAL_SECTION s_ring_lock;
static CONDITION_VARIABLE s_ring_cv;
static bool s_ring_ready;

/* ---- device ---- */
static HWAVEOUT s_dev;
static WAVEHDR s_hdr[DEV_BUFS];
static uint8_t s_buf[DEV_BUFS][DEV_BUF_BYTES];
static bool s_inflight[DEV_BUFS];
static CRITICAL_SECTION s_dev_lock; /* guards the headers and s_inflight[] */
static bool s_dev_lock_ready;
static HANDLE s_done_event; /* CALLBACK_EVENT; WHDR_DONE polling is the actual truth */
static HANDLE s_thread;
static volatile LONG s_run;
static volatile LONG s_active; /* audio_hw_set_active(): 0 = speaker paused */
static bool s_ready;
static char s_dev_name[64];

/* ---- volume ---- */
static volatile LONG s_volume = 25; /* media.c's slider default */

/* --------------------------------------------------------------- board model (opt in)

   audio_out.c's analog half cannot be reproduced by handing PCM to a sound card: the
   codec's volume register is in dB, the PA has a noise floor and thumps when it is
   switched on, and the DAC runs off the I2S clock rather than off the host's clock.
   Each of the three is modelled below, switched on by an environment variable:

     BOX3_SIM_ES8311=1         the real volume curve (register 0x32) instead of linear
     BOX3_SIM_AMP_NOISE=<dBFS> PA/codec noise floor, e.g. -80; also enables the
                               power-up and unmute thumps
     BOX3_SIM_PPM=<ppm>        I2S/DAC clock error; + means the DAC runs fast

   Two more are diagnostics for the models rather than models themselves:
   BOX3_SIM_STALL_MS (with BOX3_SIM_STALL_AT_MS) holds the feeder once so the starvation
   model has something to report, and BOX3_SIM_TAP=<file.wav> writes what the driver is
   handed to a file -- a DAC tap, not a loopback. BOX3_SIM_DRAIN_DEBUG traces the model's
   accounting. README.md has the measured numbers for all of them.

   Everything is off by default: the plain simulator is the one that just works, and every
   level here is a placeholder until someone measures it on a real board. Environment
   rather than argv because the simulator is always launched by web/sim_server.py, which
   passes no audio knobs of its own -- a variable reaches the exe through it unchanged.
   What none of this can do: sample-clock jitter (the shared-mode engine resamples this
   stream with its own clock anyway, so injected jitter would be noise pretending to be
   jitter), and the class-D carrier, which lives at 250-400 kHz, far past the 22.05 kHz
   this path can represent. */
static bool s_es8311_volume;
static bool s_amp_noise;
static double s_amp_noise_dbfs = -80.0;
static double s_dac_ppm;
/* BOX3_SIM_STALL_MS: hold the feeder once, this many feeds after the model last restarted.
   The drain model can only be shown to work where something really starves, and the media
   task on this machine never does; this makes that case reproducible (it is the host's
   stand-in for a board whose SD read or decode overruns the 93 ms of queued audio). */
static LONG s_stall_ms;
static LONG s_stall_at_feeds; /* feeds after a model restart before the stall fires */
static bool s_stall_fired;
static int s_feeds_since_restart; /* audio thread only */
static bool s_drain_debug; /* BOX3_SIM_DRAIN_DEBUG: trace the drain model's first feeds */

static bool env_flag(const char *name)
{
    const char *value = getenv(name);
    return value != NULL && value[0] != '\0' && strcmp(value, "0") != 0;
}

static void read_env_model(void)
{
    s_es8311_volume = env_flag("BOX3_SIM_ES8311");
    const char *noise = getenv("BOX3_SIM_AMP_NOISE");
    if (noise && noise[0]) {
        s_amp_noise = true;
        s_amp_noise_dbfs = atof(noise);
        /* A floor, not a signal: the knob exists to be calibrated against a
           measurement, so anything that would stop being a noise floor is refused. */
        if (s_amp_noise_dbfs > -20.0) s_amp_noise_dbfs = -20.0;
        if (s_amp_noise_dbfs < -120.0) s_amp_noise_dbfs = -120.0;
    }
    const char *ppm = getenv("BOX3_SIM_PPM");
    if (ppm && ppm[0]) {
        s_dac_ppm = atof(ppm);
        /* +-10% is already a broken clock; the bound only stops a typo from turning
           the resampler into a pitch shifter (or a stall). */
        if (s_dac_ppm > 100000.0) s_dac_ppm = 100000.0;
        if (s_dac_ppm < -100000.0) s_dac_ppm = -100000.0;
    }
    const char *stall = getenv("BOX3_SIM_STALL_MS");
    if (stall && stall[0]) {
        const long ms = atol(stall);
        if (ms > 0) s_stall_ms = ms > 5000 ? 5000 : ms;
    }
    const char *stall_at = getenv("BOX3_SIM_STALL_AT_MS");
    const long at_ms = stall_at && stall_at[0] ? atol(stall_at) : 1500;
    /* Feed quantum is 512 frames = 86 feeds a second; the point is to fire well past the
       flush a track open performs, which legitimately restarts the model. */
    s_stall_at_feeds = (LONG)(at_ms < 100 ? 1 : at_ms * (MEDIA_OUT_HZ / 512) / 1000);
    s_drain_debug = env_flag("BOX3_SIM_DRAIN_DEBUG");
}

/* Env is read once, on first use: audio_hw_init() is the only caller that matters, but
   the UI can reach the volume slider before a bring-up is retried, and which curve is in
   force has to be settled before the first sample is scaled either way. */
static bool s_env_read;

static void ensure_env_model(void)
{
    if (s_env_read) return;
    s_env_read = true;
    read_env_model();
}

/* ", "-joined list of what is switched on, for the bring-up log. */
static void model_append(char *dst, size_t cap, size_t *used, const char *text)
{
    if (*used >= cap) return;
    const int n = snprintf(dst + *used, cap - *used, "%s%s", *used ? ", " : "", text);
    if (n > 0) *used += (size_t)n;
    if (*used >= cap) *used = cap - 1;
}

/* The volume curve audio_out.c really writes. Its audio_hw_set_volume() puts the
   percentage straight into the ES8311's DAC volume register and clears or sets the
   DAC mute bit next to it:
       es_write(0x32, (percent * 255) / 100);   es_write(0x31, percent ? 0 : 0x20);
   That register is in dB: 0xBF is 0 dB, one step is 0.5 dB, 0x00 is -95.5 dB and 0xFF
   is +32 dB. A linear gain therefore sounds nothing like the board -- 25% is -64 dB
   there (a whisper), and everything above 76% is a *positive* gain, so the board's DAC
   clips at the top of the slider. s_es8311_volume makes that true here as well; the
   default stays linear so the simulator is still usable at low settings. */
static double volume_gain(int percent, bool *muted)
{
    *muted = false;
    if (!s_es8311_volume) return (double)percent / 100.0;
    *muted = percent <= 0;
    if (*muted) return 0.0;
    const int code = (percent * 255) / 100; /* the integer the firmware writes */
    return pow(10.0, (0.5 * (double)code - 95.5) / 20.0);
}

/* The PA's power-up thump and the codec's unmute click: a DC step into the amplifier.
   Let through in whole buffers, so the count is a frame count, and shaped the way the
   board's own prime is (64 stereo frames, audio_out.c's "int16_t silence[128]"). */
#define POP_FRAMES 64
#define POP_PEAK_DBFS (-40.0) /* uncalibrated: placeholder for a measured step size */
static volatile LONG s_pop_left;
static unsigned s_pop_events;

static void add_pop(int16_t *pcm, size_t frames)
{
    const LONG pending = InterlockedCompareExchange(&s_pop_left, 0, 0);
    if (pending <= 0) return;
    const double amplitude = 32768.0 * pow(10.0, POP_PEAK_DBFS / 20.0);
    size_t i = 0;
    for (; i < frames && (LONG)i < pending; ++i) {
        const int index = (int)i + (POP_FRAMES - (int)pending);
        const int value = (int)(amplitude * exp(-(double)index / 12.0));
        int l = pcm[i * 2] + value;
        int r = pcm[i * 2 + 1] + value;
        if (l > 32767) l = 32767;
        if (l < -32768) l = -32768;
        if (r > 32767) r = 32767;
        if (r < -32768) r = -32768;
        pcm[i * 2] = (int16_t)l;
        pcm[i * 2 + 1] = (int16_t)r;
    }
    /* A buffer shorter than the thump keeps the rest for the next one; a consumed thump
       has to store the zero, or the next buffer would find the old count and play it
       again (measured: one thump per 11.6 ms device buffer, 86 of them a second, until
       the counter was cleared here). A thump that arrives while one is still playing is
       merged rather than restarted: both are amplifier transients, and dropping one is
       closer to the board than a retrigger. */
    const LONG left = pending - (LONG)i;
    InterlockedExchange(&s_pop_left, left > 0 ? left : 0);
}

/* The floor the codec's output stage and the PA add *after* the digital volume, which
   is why it survives the codec's mute: pa_set(true) has no counterpart anywhere in the
   firmware, so a board at 0% has a silent DAC and a hissing amplifier. Two parts, for
   the two shapes such a floor has: white (thermal, flat) and a low-passed part that
   stands in for the 1/f rise. The dBFS knob is the RMS of the sum, so the number in
   the log is the number the knob means. */
static uint32_t s_noise_seed = 0x9E3779B9u;
static double s_noise_lp[2];

static double noise_unit(void)
{
    s_noise_seed = s_noise_seed * 1664525u + 1013904223u;
    return (double)(s_noise_seed >> 8) * (2.0 / 16777216.0) - 1.0;
}

static void add_noise_floor(int16_t *pcm, size_t frames)
{
    const double rms = 32768.0 * pow(10.0, s_amp_noise_dbfs / 20.0);
    /* Uniform white in [-a, a] has RMS a / sqrt(3). The 0.8 / 0.6 split makes the two
       independent halves sum to the requested RMS (0.8^2 + 0.6^2 = 1). */
    const double white_peak = rms * 0.8 * sqrt(3.0);
    /* One pole y += alpha (x - y) scales uniform white by sqrt(alpha / (2 - alpha)). */
    const double alpha = 0.05;
    const double lp_rms = sqrt(alpha / (2.0 - alpha)) / sqrt(3.0);
    const double lp_gain = rms * 0.6 / lp_rms;
    for (size_t i = 0; i < frames; ++i) {
        for (int c = 0; c < 2; ++c) {
            const double white = noise_unit() * white_peak;
            s_noise_lp[c] += alpha * (noise_unit() - s_noise_lp[c]);
            int v = pcm[i * 2 + c] + (int)(white + s_noise_lp[c] * lp_gain);
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            pcm[i * 2 + c] = (int16_t)v;
        }
    }
}

/* audio_out.c's DMA drain model, kept because it answers the question "was anything
   lost?" with milliseconds instead of a guess. Its ring is 8 x 512 frames and
   auto_clear zeroes every buffer the peripheral retires while the output task is
   behind, so a late feed is audible as whole 512-frame blocks of silence. The device
   queue here has exactly the same shape (DEV_BUFS x DEV_BUF_BYTES = 8 x 512 frames), so
   the same model applies: refilled by what really reached the driver, drained by wall
   time, and reported with the board's own line when it goes negative.

   One deliberate difference: the bookkeeping is in frames, not in milliseconds rounded
   down. The board's 2048-frame quantum is ~46.44 ms and its i2s_channel_write blocks
   until the DMA has room, so the 0.44 ms its `/1000` throws away on both sides cancels.
   Here the quantum is 512 frames (~11.61 ms) and waveOutWrite returns as soon as the
   buffer is queued, so the feed timestamps carry the feeder's own jitter (measured: a
   5 ms wait granularity) and rounding each of them down turned that jitter into a
   *systematic* deficit -- 843 ms of phantom starvation in 52 s of clean playback.
   Counting frames with the remainder carried keeps the drain rate exact at 44100
   frames/s, so what is reported is silence the DAC really was not given. */
#define DEV_RING_FRAMES (DEV_BUFS * 512)
static int64_t s_dev_last_us; /* 0 while the model is not running */
static int64_t s_dev_queued_frames;
static int64_t s_dev_drain_rem; /* carry, so the drain stays exactly 44100 frames/s */
static int64_t s_starve_window_us;
static int32_t s_starve_worst_ms;
static int32_t s_starve_events;
static int64_t s_starved_frames; /* total silence handed to the DAC this session */
static int s_drain_debug_seen;

static void dev_model_restart(const char *why)
{
    s_dev_last_us = 0;
    s_dev_queued_frames = 0;
    s_dev_drain_rem = 0;
    s_drain_debug_seen = 0;
    s_feeds_since_restart = 0;
    if (s_drain_debug) ESP_LOGI(TAG, "drain model restarted: %s", why);
}

/* Exactly audio_out.c's accounting: wall time drains the queue, a successful feed
   refills it, and the interval is taken at face value. Two host-specific cases were
   measured against the alternative of excusing a blocked write, and they say to leave
   it alone: the driver's ~300 ms spool-up block happens right after an activation, and
   an activation restarts the model, so the first feed absorbs it for free; and excusing
   the block hid real starvation -- an injected 800 ms stall was reported as 0 ms,
   because the re-fill write after the stall was itself the blocked one. */
static void note_dev_feed(size_t frames, int64_t done_us)
{
    if (s_dev_last_us) {
        const int64_t elapsed_us = done_us - s_dev_last_us;
        /* frames the DAC took in this interval: us * 44100 / 1e6, with the remainder
           carried into the next call so the drain rate is exact, not rounded. */
        const int64_t scaled = elapsed_us * MEDIA_OUT_HZ + s_dev_drain_rem;
        const int64_t drained = scaled / 1000000;
        s_dev_drain_rem = scaled % 1000000;
        /* BOX3_SIM_DRAIN_DEBUG: the first feeds of each activation, so the model can be
           read feed by feed when a number in the log does not make sense. */
        if (s_drain_debug && s_drain_debug_seen < 40) {
            ++s_drain_debug_seen;
            ESP_LOGW(TAG, "drain: fed %u frames after %lld ms (drained %lld), queued was %lld", (unsigned)frames,
                     (long long)(elapsed_us / 1000), (long long)drained, (long long)s_dev_queued_frames);
        }
        s_dev_queued_frames -= drained;
        if (s_dev_queued_frames < 0) {
            const int64_t starved = -s_dev_queued_frames;
            const int32_t starved_ms = (int32_t)((starved * 1000 + MEDIA_OUT_HZ / 2) / MEDIA_OUT_HZ);
            if (starved_ms > s_starve_worst_ms) s_starve_worst_ms = starved_ms;
            ++s_starve_events;
            s_starved_frames += starved;
            /* One line per 5 s at most, carrying the worst of the window: same wording
               as audio_out.c, so the two logs can be read side by side. */
            if (!s_starve_window_us || done_us - s_starve_window_us >= 5000000) {
                s_starve_window_us = done_us;
                ESP_LOGW(TAG, "output starved: %ld ms of silence fed to the DAC (worst %ld ms, %ld events)",
                         (long)starved_ms, (long)s_starve_worst_ms, (long)s_starve_events);
                s_starve_worst_ms = 0;
                s_starve_events = 0;
            }
            s_dev_queued_frames = 0;
        }
    }
    s_dev_last_us = done_us;
    s_dev_queued_frames += (int64_t)frames;
    if (s_dev_queued_frames > DEV_RING_FRAMES) s_dev_queued_frames = DEV_RING_FRAMES;
}

/* Host-only diagnostic: everything the driver is handed, after the gain and after the
   analog stage, written to a 16-bit stereo WAV -- a tap on the DAC input, not a
   loopback (it says what left this process, not what the speaker did with it). It is
   how the analog model below is measured: the machine's own capture endpoints are a
   user setting, and this is not. Path from BOX3_SIM_TAP; unbuffered so a short run
   killed from outside still leaves a readable file. */
static FILE *s_tap;
static bool s_tap_checked;
static int64_t s_tap_frames;

static void tap_put32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)value;
    dst[1] = (uint8_t)(value >> 8);
    dst[2] = (uint8_t)(value >> 16);
    dst[3] = (uint8_t)(value >> 24);
}

static void tap_put16(uint8_t *dst, uint16_t value)
{
    dst[0] = (uint8_t)value;
    dst[1] = (uint8_t)(value >> 8);
}

static void tap_header(uint8_t *header, uint32_t data_bytes)
{
    memcpy(header, "RIFF", 4);
    tap_put32(header + 4, 36 + data_bytes);
    memcpy(header + 8, "WAVEfmt ", 8);
    tap_put32(header + 16, 16);                                  /* PCM format chunk */
    tap_put16(header + 20, 1);                                   /* WAVE_FORMAT_PCM */
    tap_put16(header + 22, 2);                                   /* channels */
    tap_put32(header + 24, MEDIA_OUT_HZ);                        /* sample rate */
    tap_put32(header + 28, MEDIA_OUT_HZ * 4);                    /* byte rate */
    tap_put16(header + 32, 4);                                   /* block align */
    tap_put16(header + 34, 16);                                  /* bits per sample */
    memcpy(header + 36, "data", 4);
    tap_put32(header + 40, data_bytes);
}

static void tap_write(const int16_t *pcm, size_t frames)
{
    if (!s_tap_checked) {
        s_tap_checked = true;
        const char *path = getenv("BOX3_SIM_TAP");
        if (path && path[0]) {
            s_tap = fopen(path, "wb");
            if (s_tap) {
                uint8_t header[44] = { 0 };
                setvbuf(s_tap, NULL, _IONBF, 0);
                tap_header(header, 0); /* sizes are patched when the stream closes */
                fwrite(header, 1, sizeof(header), s_tap);
                ESP_LOGI(TAG, "DAC tap: writing %s (44100 Hz 2 ch 16 bit; not a loopback)", path);
            } else {
                ESP_LOGW(TAG, "DAC tap: cannot write \"%s\"", path);
            }
        }
    }
    if (!s_tap) return;
    fwrite(pcm, sizeof(int16_t) * 2, frames, s_tap);
    s_tap_frames += (int64_t)frames;
}

static void tap_close(void)
{
    if (!s_tap) return;
    uint8_t header[44];
    tap_header(header, (uint32_t)(s_tap_frames * 4));
    fseek(s_tap, 0, SEEK_SET);
    fwrite(header, 1, sizeof(header), s_tap);
    fclose(s_tap);
    s_tap = NULL;
    ESP_LOGI(TAG, "DAC tap: closed after %lld frames (%.1f s)", (long long)s_tap_frames,
             (double)s_tap_frames / (double)MEDIA_OUT_HZ);
}

/* ---- resampler state; only the producer touches it ---- */
static float s_cursor;
static int s_stream_hz;
static bool s_stream_primed;
static int16_t s_last_l;
static int16_t s_last_r;

/* ---- stats, for the once-a-second line ---- */
static LONG s_pushed_frames;
static LONG s_underruns;
static LONG s_write_failures;
static int s_peak; /* largest |sample| handed to the driver since the last report */
static int64_t s_last_report_us;
static int64_t s_last_feed_us;
static int64_t s_last_stall_log;
static int64_t s_activated_us;

/* ------------------------------------------------------------------ ring I/O */

/* Append to the ring, blocking while it is full: the same back-pressure
   audio_out.c's pcm_push() gives the media task, with PUSH_TIMEOUT_MS as the cap
   before the slice is dropped and reported. */
static bool ring_push(const int16_t *pcm, size_t bytes, DWORD timeout_ms)
{
    if (bytes > AUDIO_RING_BYTES) return false;
    EnterCriticalSection(&s_ring_lock);
    const DWORD deadline = GetTickCount() + timeout_ms;
    while (s_ring_used + bytes > AUDIO_RING_BYTES) {
        const DWORD now = GetTickCount();
        if ((int32_t)(deadline - now) <= 0) break;
        SleepConditionVariableCS(&s_ring_cv, &s_ring_lock, (DWORD)(deadline - now));
    }
    const bool fits = s_ring_used + bytes <= AUDIO_RING_BYTES;
    if (fits) {
        const uint8_t *src = (const uint8_t *)pcm;
        size_t left = bytes;
        while (left > 0) {
            const size_t chunk =
                (AUDIO_RING_BYTES - s_ring_head) < left ? (AUDIO_RING_BYTES - s_ring_head) : left;
            memcpy(s_ring + s_ring_head, src, chunk);
            s_ring_head = (s_ring_head + chunk) % AUDIO_RING_BYTES;
            src += chunk;
            left -= chunk;
        }
        s_ring_used += bytes;
    }
    LeaveCriticalSection(&s_ring_lock);
    if (fits) WakeAllConditionVariable(&s_ring_cv);
    return fits;
}

/* Take up to `bytes` out of the ring; 0 means nothing arrived in time. The output
   task stays quiet then, which is what the board does too: its DMA ring drains into
   silence and resumes when the producer catches up. */
static size_t ring_pop(void *dst, size_t bytes, DWORD timeout_ms)
{
    EnterCriticalSection(&s_ring_lock);
    const DWORD deadline = GetTickCount() + timeout_ms;
    while (s_ring_used == 0 && InterlockedCompareExchange(&s_run, 1, 1)) {
        const DWORD now = GetTickCount();
        if ((int32_t)(deadline - now) <= 0) break;
        SleepConditionVariableCS(&s_ring_cv, &s_ring_lock, (DWORD)(deadline - now));
    }
    size_t got = 0;
    if (s_ring_used > 0) {
        got = s_ring_used < bytes ? s_ring_used : bytes;
        uint8_t *out = (uint8_t *)dst;
        size_t left = got;
        while (left > 0) {
            const size_t chunk =
                (AUDIO_RING_BYTES - s_ring_tail) < left ? (AUDIO_RING_BYTES - s_ring_tail) : left;
            memcpy(out, s_ring + s_ring_tail, chunk);
            s_ring_tail = (s_ring_tail + chunk) % AUDIO_RING_BYTES;
            out += chunk;
            left -= chunk;
        }
        s_ring_used -= got;
    }
    LeaveCriticalSection(&s_ring_lock);
    if (got) WakeAllConditionVariable(&s_ring_cv);
    return got;
}

static void ring_drop(void)
{
    EnterCriticalSection(&s_ring_lock);
    s_ring_used = 0;
    s_ring_head = 0;
    s_ring_tail = 0;
    LeaveCriticalSection(&s_ring_lock);
    WakeAllConditionVariable(&s_ring_cv);
}

/* ------------------------------------------------------------- device control */

/* The "amplifier": scale what goes to the driver. A percentage with a linear gain
   unless BOX3_SIM_ES8311 asked for the codec's own dB curve, in which case this is
   literally the register the board writes (see volume_gain). 0% is silence in this
   process either way; it never touches the system mute. The measured peak is of the
   signal, before any noise floor is added, so it stays comparable between runs. */
static void apply_gain_and_measure(int16_t *pcm, size_t bytes)
{
    const int volume = (int)InterlockedCompareExchange(&s_volume, 0, 0);
    int peak = s_peak;
    if (s_es8311_volume) {
        bool muted = false;
        const double gain = volume_gain(volume, &muted);
        for (size_t i = 0; i < bytes / 2; ++i) {
            /* A positive gain really does clip: 76..100% on the board is above 0 dB,
               and 100% is +32 dB. Clamping is the model of what the DAC does, not a
               guard against a mistake. */
            double scaled = (double)pcm[i] * gain;
            if (scaled > 32767.0) scaled = 32767.0;
            if (scaled < -32768.0) scaled = -32768.0;
            const int v = (int)lround(scaled);
            pcm[i] = (int16_t)v;
            const int a = v < 0 ? -v : v;
            if (a > peak) peak = a;
        }
        s_peak = peak;
        return;
    }
    const int gain_q8 = (volume * 256) / 100; /* 0..256 */
    if (gain_q8 == 256) {
        for (size_t i = 0; i < bytes / 2; ++i) {
            const int v = pcm[i];
            const int a = v < 0 ? -v : v;
            if (a > peak) peak = a;
        }
    } else {
        for (size_t i = 0; i < bytes / 2; ++i) {
            const int scaled = (pcm[i] * gain_q8) >> 8;
            pcm[i] = (int16_t)scaled;
            const int a = scaled < 0 ? -scaled : scaled;
            if (a > peak) peak = a;
        }
    }
    s_peak = peak;
}

static int64_t qpc_us(void)
{
    static LARGE_INTEGER frequency;
    static bool have_frequency;
    if (!have_frequency) {
        QueryPerformanceFrequency(&frequency);
        have_frequency = true;
    }
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    /* Split, not multiplied first: the raw counter is already large enough that
       counter * 1000000 would overflow after a few days of uptime. */
    return (int64_t)(counter.QuadPart / frequency.QuadPart) * 1000000 +
           (int64_t)((counter.QuadPart % frequency.QuadPart) * 1000000 / frequency.QuadPart);
}

/* One helper for the two drop paths in audio_hw_write(). The numbers are what tell a
   slow disk from a speaker that stopped consuming: how full the ring was, how much
   the driver had already been fed, and how long ago the output was switched on. */
static void report_dropped_slice(size_t bytes)
{
    EnterCriticalSection(&s_ring_lock);
    const size_t used = s_ring_used;
    LeaveCriticalSection(&s_ring_lock);
    const int64_t since_on = s_activated_us ? (qpc_us() - s_activated_us) / 1000 : -1;
    ESP_LOGW(TAG, "PCM ring still full after %d ms (used=%u of %d, push=%u, pushed=%ld frames, active for %lld ms)",
             PUSH_TIMEOUT_MS, (unsigned)used, AUDIO_RING_BYTES, (unsigned)bytes,
             (long)InterlockedCompareExchange(&s_pushed_frames, 0, 0), (long long)since_on);
}

/* Once a second while playing: what left this process, and what the device really
   consumed. This is the only way to tell "no sound" from "no samples" without
   listening, so it prints the device, its own position clock and the peak sent. */
static void report(bool force)
{
    if (!s_ready) return;
    const int64_t us = qpc_us();
    if (!force && us - s_last_report_us < 1000000) return;
    s_last_report_us = us;

    MMTIME position;
    memset(&position, 0, sizeof(position));
    position.wType = TIME_BYTES;
    double device_s = -1.0;
    if (waveOutGetPosition(s_dev, &position, sizeof(position)) == MMSYSERR_NOERROR && position.wType == TIME_BYTES) {
        device_s = (double)position.u.cb / (double)(MEDIA_OUT_HZ * 4);
    }
    EnterCriticalSection(&s_ring_lock);
    const size_t used = s_ring_used;
    LeaveCriticalSection(&s_ring_lock);

    const int peak = s_peak;
    s_peak = 0;
    const LONG pushed = InterlockedCompareExchange(&s_pushed_frames, 0, 0);
    const int volume = (int)InterlockedCompareExchange(&s_volume, 0, 0);
    /* The gain field says which curve is in force, because "25%" is -12 dB with the
       linear gain and -64 dB with the board's: the two cannot be compared by number. */
    char gain_text[48];
    if (s_es8311_volume) {
        bool muted = false;
        const double gain = volume_gain(volume, &muted);
        if (muted) {
            snprintf(gain_text, sizeof(gain_text), "%d%% (ES8311 mute)", volume);
        } else {
            snprintf(gain_text, sizeof(gain_text), "%d%% (ES8311 %+.1f dB)", volume, 20.0 * log10(gain));
        }
    } else {
        snprintf(gain_text, sizeof(gain_text), "%d%% (linear)", volume);
    }
    ESP_LOGI(TAG, "audio_out: %s, pushed=%ld frames (%.1f s), underruns=%ld, writes_failed=%ld, starved=%ldms, "
                  "ring=%d%%, dev_pos=%.1fs, peak=%.3f, gain=%s",
             InterlockedCompareExchange(&s_active, 1, 1) ? "playing" : "paused", (long)pushed,
             (double)pushed / (double)MEDIA_OUT_HZ, (long)InterlockedCompareExchange(&s_underruns, 0, 0),
             (long)InterlockedCompareExchange(&s_write_failures, 0, 0),
             (long)((s_starved_frames * 1000 + MEDIA_OUT_HZ / 2) / MEDIA_OUT_HZ),
             (int)(used * 100 / AUDIO_RING_BYTES), device_s, (double)peak / 32768.0, gain_text);
}

/* audio_out.c's audio_out_task: pop from the ring and hand it to the driver. Its
   whole job is to keep the driver fed while the media task is busy with a decode. */
static DWORD WINAPI audio_out_task(LPVOID param)
{
    (void)param;
    while (InterlockedCompareExchange(&s_run, 1, 1)) {
        if (!InterlockedCompareExchange(&s_active, 1, 1)) {
            /* Paused, not stopped: the ring keeps its PCM and the driver keeps its
               queue, so resuming continues where it stopped. The waiting is on the
               ring's condition variable, not a sleep, because audio_hw_set_active(true)
               signals exactly that: audio_out.c wakes its output task with a task
               notify for the same reason ("rather than let it find out up to one poll
               interval later"), and on the host a missed wake-up means the producer's
               first burst fills the whole ring before anyone drains it. */
            EnterCriticalSection(&s_ring_lock);
            SleepConditionVariableCS(&s_ring_cv, &s_ring_lock, 20);
            LeaveCriticalSection(&s_ring_lock);
            continue;
        }
        report(false);

        EnterCriticalSection(&s_dev_lock);
        for (int i = 0; i < DEV_BUFS; ++i) {
            if (s_inflight[i] && (s_hdr[i].dwFlags & WHDR_DONE)) s_inflight[i] = false;
        }
        /* A speaker that stops consuming while the media task keeps producing is the
           one failure that looks like "no sound" from the outside, so say so with the
           state that explains it instead of leaving a silent ring behind. */
        const int64_t feed_us = qpc_us();
        if (s_last_feed_us && feed_us - s_last_feed_us > 250000 && feed_us - s_last_stall_log > 1000000) {
            s_last_stall_log = feed_us;
            int inflight = 0;
            for (int i = 0; i < DEV_BUFS; ++i) {
                if (s_inflight[i]) inflight++;
            }
            EnterCriticalSection(&s_ring_lock);
            const size_t used = s_ring_used;
            LeaveCriticalSection(&s_ring_lock);
            ESP_LOGW(TAG, "output stalled %lld ms (inflight=%d/%d, ring=%d%%)", (long long)((feed_us - s_last_feed_us) / 1000),
                     inflight, DEV_BUFS, (int)(used * 100 / AUDIO_RING_BYTES));
        }
        int slot = -1;
        for (int i = 0; i < DEV_BUFS; ++i) {
            if (!s_inflight[i]) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            LeaveCriticalSection(&s_dev_lock);
            WaitForSingleObject(s_done_event, 5);
            continue;
        }
        /* BOX3_SIM_STALL_MS, once, this many feeds after the model last restarted: hold
           the feeder long enough that the 93 ms already queued cannot cover it.
           Everything else about the path is unchanged, so what the drain model reports
           afterwards is its own answer to a stall nothing else in this simulator
           produces. The count is what makes it land inside a playback: armed any earlier
           it slept during the boot prime (where nothing plays), and armed on the first
           feed it raced the flush that a track open performs, which restarts the model
           and legitimately excuses the gap. */
        if (s_stall_ms > 0 && !s_stall_fired && s_feeds_since_restart >= s_stall_at_feeds) {
            s_stall_fired = true;
            ESP_LOGW(TAG, "stall injection: feeder held for %ld ms (BOX3_SIM_STALL_MS)", (long)s_stall_ms);
            Sleep((DWORD)s_stall_ms);
        }
        const size_t got = ring_pop(s_buf[slot], DEV_BUF_BYTES, POP_TIMEOUT_MS);
        if (got == 0) {
            InterlockedIncrement(&s_underruns);
            LeaveCriticalSection(&s_dev_lock);
            continue;
        }
        apply_gain_and_measure((int16_t *)s_buf[slot], got);
        /* Everything past the DAC volume is analog: the PA's floor and the thump of a
           codec unmute or a PA enable land here, on what is about to reach the driver. */
        if (s_amp_noise) {
            const size_t frames = got / 4;
            add_noise_floor((int16_t *)s_buf[slot], frames);
            add_pop((int16_t *)s_buf[slot], frames);
        }
        s_hdr[slot].dwBufferLength = (DWORD)got;
        s_hdr[slot].dwFlags &= ~WHDR_DONE;
        s_inflight[slot] = true;
        int inflight_now = 0;
        for (int i = 0; i < DEV_BUFS; ++i) {
            if (s_inflight[i]) inflight_now++;
        }
        const int64_t write_start = qpc_us();
        const MMRESULT written = waveOutWrite(s_dev, &s_hdr[slot], sizeof(WAVEHDR));
        const int64_t write_us = qpc_us() - write_start;
        /* A write that sits in the driver is the one thing that can starve the ring.
           The board's i2s_channel_write blocks the same way, so this is reported
           rather than worked around: the numbers say whether the consumer is stuck
           in the driver or simply not being scheduled. */
        if (write_us > 20000) {
            ESP_LOGW(TAG, "waveOutWrite blocked %lld ms (%u bytes, buffer %d, %d in flight)", (long long)(write_us / 1000),
                     (unsigned)got, slot, inflight_now);
        }
        if (written != MMSYSERR_NOERROR) {
            s_inflight[slot] = false;
            const LONG failures = InterlockedIncrement(&s_write_failures);
            if (failures == 1 || (failures % 100) == 0) {
                ESP_LOGW(TAG, "waveOutWrite failed (%ld times so far)", (long)failures);
            }
            LeaveCriticalSection(&s_dev_lock);
            continue;
        }
        InterlockedExchangeAdd(&s_pushed_frames, (LONG)(got / 4));
        /* Only what really reached the driver is tapped: a write that failed above put
           nothing in front of the DAC. */
        tap_write((const int16_t *)s_buf[slot], got / 4);
        note_dev_feed(got / 4, qpc_us());
        ++s_feeds_since_restart;
        s_last_feed_us = qpc_us();
        LeaveCriticalSection(&s_dev_lock);
    }
    return 0;
}

static void prepare_all(void)
{
    for (int i = 0; i < DEV_BUFS; ++i) {
        memset(&s_hdr[i], 0, sizeof(s_hdr[i]));
        s_hdr[i].lpData = (LPSTR)s_buf[i];
        s_hdr[i].dwBufferLength = DEV_BUF_BYTES;
        if (waveOutPrepareHeader(s_dev, &s_hdr[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
            ESP_LOGW(TAG, "waveOutPrepareHeader failed for buffer %d", i);
        }
    }
}

static void unprepare_all(void)
{
    for (int i = 0; i < DEV_BUFS; ++i) {
        if (s_hdr[i].dwFlags & WHDR_PREPARED) {
            waveOutUnprepareHeader(s_dev, &s_hdr[i], sizeof(WAVEHDR));
        }
        s_inflight[i] = false;
    }
}

/* ------------------------------------------------------------------- contract */

bool audio_hw_init(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t aw)
{
    (void)bus;
    (void)aw;
    ensure_env_model();
    /* media.c retries a failed bring-up, so a second call must not leak another
       device or thread. */
    if (s_ready) return true;
    if (!s_ring_ready) {
        InitializeCriticalSection(&s_ring_lock);
        InitializeConditionVariable(&s_ring_cv);
        s_ring_ready = true;
    }
    if (!s_dev_lock_ready) {
        InitializeCriticalSection(&s_dev_lock);
        s_dev_lock_ready = true;
    }

    WAVEFORMATEX format;
    memset(&format, 0, sizeof(format));
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = 2;
    format.nSamplesPerSec = MEDIA_OUT_HZ;
    format.wBitsPerSample = 16;
    format.nBlockAlign = (WORD)(format.nChannels * format.wBitsPerSample / 8);
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;

    s_done_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    /* WAVE_MAPPER + shared mode: whichever device the user has selected stays
       selected, and Windows resamples in the audio engine if its mix format
       differs from 44.1 kHz. */
    const MMRESULT opened = waveOutOpen(&s_dev, WAVE_MAPPER, &format, (DWORD_PTR)s_done_event, 0, CALLBACK_EVENT);
    if (opened != MMSYSERR_NOERROR) {
        ESP_LOGE(TAG, "no output device: waveOutOpen failed (%u) -- the simulator runs without a speaker", opened);
        if (s_done_event) {
            CloseHandle(s_done_event);
            s_done_event = NULL;
        }
        return false;
    }
    prepare_all();

    WAVEOUTCAPSA caps;
    /* WAVE_MAPPER is a pseudo-device: waveOutGetID() hands back the mapper itself and
       its caps name is always "Microsoft Sound Mapper", so the *endpoint* name cannot
       be resolved through waveOut at all. Say which is which rather than print a name
       that looks like a device; web/audio_check.py (loopback recording) is what names
       the endpoint in practice. */
    if (waveOutGetDevCapsA((UINT_PTR)s_dev, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
        snprintf(s_dev_name, sizeof(s_dev_name), "WAVE_MAPPER -> %s", caps.szPname);
    } else {
        snprintf(s_dev_name, sizeof(s_dev_name), "default output device");
    }
    /* Read-only, and the first thing to check when "the simulator makes no sound": on
       Windows the per-app slider in the volume mixer is remembered per executable, and a
       stream opened at a reduced session volume is silent at the speaker while every
       number in this log still looks right. The simulator never sets this value -- see
       the note at the top of this file -- it only reports it, and WAVE_MAPPER's 0xFFFF
       means the driver does not track it. */
    DWORD wave_volume = 0;
    if (waveOutGetVolume(s_dev, &wave_volume) == MMSYSERR_NOERROR && wave_volume != 0xFFFFFFFF) {
        ESP_LOGI(TAG, "process wave volume: left %u%%, right %u%% (read only; set in the Windows volume mixer)",
                 (unsigned)(LOWORD(wave_volume) * 100 / 0xFFFF), (unsigned)(HIWORD(wave_volume) * 100 / 0xFFFF));
    } else {
        ESP_LOGI(TAG, "process wave volume: the driver reports none (0xFFFFFFFF); the system mixer still applies");
    }

    s_ready = true;
    InterlockedExchange(&s_run, 1);
    s_thread = CreateThread(NULL, 65536, audio_out_task, NULL, 0, NULL);
    if (!s_thread) {
        ESP_LOGE(TAG, "audio output thread was not started");
        waveOutClose(s_dev);
        s_dev = NULL;
        s_ready = false;
        return false;
    }

    ESP_LOGI(TAG, "Speaker ready: \"%s\", %d Hz 2 ch, %d ms device queue (shared mode; system volume untouched)",
             s_dev_name, MEDIA_OUT_HZ, (int)((DEV_BUFS * DEV_BUF_BYTES / 4) * 1000 / MEDIA_OUT_HZ));
    if (s_es8311_volume || s_amp_noise || s_dac_ppm != 0.0) {
        char model[160] = { 0 };
        size_t used = 0;
        char part[48];
        if (s_es8311_volume) model_append(model, sizeof(model), &used, "ES8311 volume curve");
        if (s_amp_noise) {
            snprintf(part, sizeof(part), "PA noise floor %.1f dBFS", s_amp_noise_dbfs);
            model_append(model, sizeof(model), &used, part);
        }
        if (s_dac_ppm != 0.0) {
            snprintf(part, sizeof(part), "DAC clock %+.0f ppm", s_dac_ppm);
            model_append(model, sizeof(model), &used, part);
        }
        ESP_LOGI(TAG, "board model: %s -- levels are placeholders until measured (README.md)", model);
        if (s_amp_noise) {
            ESP_LOGI(TAG, "board model: PA enable thump %.0f dBFS, %u event(s)", POP_PEAK_DBFS, s_pop_events);
        }
    } else {
        ESP_LOGI(TAG, "board model: off (BOX3_SIM_ES8311 / BOX3_SIM_AMP_NOISE / BOX3_SIM_PPM turn on the codec volume "
                      "curve, the PA noise floor and the DAC clock error)");
    }
    /* The board's prime, kept as-is: a little silence goes into the path and the
       output is switched off again -- priming the path is not playing. (A longer
       silence pre-roll was tried to move the driver's ~300 ms startup block to boot;
       measured, the block returns on every restart anyway, so PUSH_TIMEOUT_MS is what
       keeps it harmless and the boot stays fast.) */
    int16_t silence[128] = { 0 };
    if (s_amp_noise) {
        /* pa_set(true) has just happened on the board's side of this call: the enable
           step is what makes the thump. It is scheduled for the analog stage instead of
           being mixed into the prime here, because the thump is *after* the codec's
           digital volume -- scaling it with the slider would be wrong, and at a low
           volume it would vanish, which the board's PA does not do. */
        InterlockedExchange(&s_pop_left, POP_FRAMES);
        ++s_pop_events;
        ESP_LOGI(TAG, "PA enable: modelled thump, %d frames at %.0f dBFS (uncalibrated)", POP_FRAMES, POP_PEAK_DBFS);
    }
    dev_model_restart("bring-up prime");
    audio_hw_write(silence, 64, 2, MEDIA_OUT_HZ);
    audio_hw_set_active(false);
    return true;
}

bool audio_hw_ok(void) { return s_ready; }

void audio_hw_set_volume(int percent)
{
    ensure_env_model();
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    /* The codec's mute bit is switched with no ramp (reg 0x31), and the amplifier is
       still enabled under it, so leaving 0% steps the DC level: that is the click. */
    const LONG previous = InterlockedExchange(&s_volume, percent);
    if (s_amp_noise && previous == 0 && percent > 0) {
        InterlockedExchange(&s_pop_left, POP_FRAMES);
        ++s_pop_events;
    }
}

void audio_hw_reset_stream(void)
{
    s_cursor = 0;
    s_stream_hz = 0;
    s_stream_primed = false;
    s_last_l = s_last_r = 0;
}

void audio_hw_flush_output(void)
{
    if (!s_ready) return;
    /* Drop what has not gone out yet, and nothing more. The board does exactly this:
       audio_out.c resets its PCM ring and restarts the DMA *model*, but never stops
       the I2S channel, so the 93 ms already queued there still plays out -- "the DMA
       ring still holds up to 93 ms of the stream being dropped". Mirroring that is
       also what keeps a track jump cheap: waveOutReset() + unprepare/prepare of all
       eight buffers measures ~300 ms on this machine, and paying that right when the
       new track starts is exactly when it is audible (measured: 305 ms of stalled
       output and 17 underruns at the first Play). The device queue here is bounded by
       DEV_BUFS, so the old stream cannot outlive 93 ms plus the engine's own
       buffering. */
    ring_drop();
    /* audio_out.c restarts the drain model here too: the DMA ring still holds up to
       93 ms of the stream being dropped, and without this that drain reads as
       starvation once feeding resumes. */
    dev_model_restart("flush");
}

void audio_hw_set_active(bool on)
{
    if (!s_ready) return;
    const bool was = InterlockedExchange(&s_active, on ? 1 : 0) != 0;
    if (on && !was) {
        s_activated_us = qpc_us();
        /* The stall detector counts from the last successful hand-off, so a resume
           must not inherit the timestamps of the pause it just left (or the first
           iteration reports the whole pause as a stall). The drain model is restarted
           for the same reason, and audio_out.c restarts its own on activation. */
        s_last_feed_us = s_activated_us;
        dev_model_restart("activation");
        waveOutRestart(s_dev);
        WakeAllConditionVariable(&s_ring_cv);
        report(true);
    } else if (!on && was) {
        /* Nothing is being handed over while paused: stop the stall clock with it. */
        s_last_feed_us = 0;
        waveOutPause(s_dev);
        report(true);
    }
}

/* Producer side, called by the media task. Resampling and the mono->stereo
   interleave follow audio_out.c: linear interpolation to MEDIA_OUT_HZ as (l,r)
   pairs, resuming from the last sample so a rate change or a pause does not click,
   and the same 250 ms push timeout, which is what stops the media task from running
   arbitrarily far ahead of the DAC. */
bool audio_hw_write(const int16_t *pcm, int frames, int channels, int sample_hz)
{
    if (!s_ready || !pcm || frames <= 0 || channels < 1 || sample_hz <= 0) return false;
    if (sample_hz < AUDIO_MIN_HZ || sample_hz > AUDIO_MAX_HZ) {
        static bool warned;
        const int clamped = sample_hz < AUDIO_MIN_HZ ? AUDIO_MIN_HZ : AUDIO_MAX_HZ;
        if (!warned) {
            warned = true;
            ESP_LOGW(TAG, "sample rate %d Hz out of range, clamped to %d Hz", sample_hz, clamped);
        }
        sample_hz = clamped;
    }
    if (s_stream_hz != sample_hz) {
        s_stream_hz = sample_hz;
        s_cursor = 0;
        s_stream_primed = false;
    }
    /* audio_out.c's step, plus the one error the board has and the host does not get for
       free: BOX3_SIM_PPM models the I2S clock that consumes the result. +ppm means the
       DAC runs fast, so a source frame lasts less wall time and the stream drifts early
       by ppm * t (300 ppm is 1.1 s an hour). The host path has an uncontrolled ppm of its
       own -- the sound card's crystal against QPC -- so this knob exists for a chosen,
       repeatable offset big enough to measure, not to make the two paths agree. */
    const float step = (float)sample_hz / (float)MEDIA_OUT_HZ * (float)(1.0 + s_dac_ppm * 1e-6);
    static int16_t block[2048];
    int filled = 0;
    if (!s_stream_primed) {
        s_last_l = pcm[0];
        s_last_r = channels > 1 ? pcm[1] : pcm[0];
        s_stream_primed = true;
    }
    while (s_cursor < (float)frames) {
        const int index = (int)s_cursor;
        if (index >= frames) break;
        const float fraction = s_cursor - (float)index;
        const int16_t l1 = pcm[index * channels];
        const int16_t r1 = channels > 1 ? pcm[index * channels + 1] : l1;
        const int16_t l0 = index == 0 ? s_last_l : pcm[(index - 1) * channels];
        const int16_t r0 = index == 0 ? s_last_r : (channels > 1 ? pcm[(index - 1) * channels + 1] : l0);
        block[filled++] = (int16_t)(l0 + (int)((l1 - l0) * fraction));
        block[filled++] = (int16_t)(r0 + (int)((r1 - r0) * fraction));
        s_cursor += step;
        if (filled >= 2048) {
            filled = 0;
            if (!ring_push(block, 2048 * sizeof(int16_t), PUSH_TIMEOUT_MS)) {
                report_dropped_slice(2048 * sizeof(int16_t));
                audio_hw_reset_stream();
                return false;
            }
        }
    }
    s_last_l = pcm[(frames - 1) * channels];
    s_last_r = channels > 1 ? pcm[(frames - 1) * channels + 1] : s_last_l;
    s_cursor -= (float)frames;
    if (s_cursor < 0) s_cursor = 0;
    if (filled <= 0) return true;
    if (!ring_push(block, (size_t)filled * sizeof(int16_t), PUSH_TIMEOUT_MS)) {
        report_dropped_slice((size_t)filled * sizeof(int16_t));
        audio_hw_reset_stream();
        return false;
    }
    return true;
}

/* Host-only. The board never tears its codec down, but the simulator has to let go
   of the output device on exit; stopping the stream first keeps the last queued
   93 ms from clicking. Called by sim_main.c after the quit command. */
void host_audio_shutdown(void)
{
    /* Before the early return: a tap that was opened has to get its sizes patched even
       if the device never came up. */
    tap_close();
    if (!s_ready) return;
    InterlockedExchange(&s_run, 0);
    WakeAllConditionVariable(&s_ring_cv);
    waveOutReset(s_dev);
    if (s_thread) {
        WaitForSingleObject(s_thread, 500);
        CloseHandle(s_thread);
        s_thread = NULL;
    }
    EnterCriticalSection(&s_dev_lock);
    unprepare_all();
    LeaveCriticalSection(&s_dev_lock);
    waveOutClose(s_dev);
    s_dev = NULL;
    s_ready = false;
    if (s_done_event) {
        CloseHandle(s_done_event);
        s_done_event = NULL;
    }
    ESP_LOGI(TAG, "audio_out: closed (pushed=%ld frames total)", (long)InterlockedCompareExchange(&s_pushed_frames, 0, 0));
}
