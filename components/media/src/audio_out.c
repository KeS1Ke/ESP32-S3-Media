#include "media_internal.h"

#include <string.h>

#include "board.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "box3_audio";

#define ES8311_ADDR 0x18
#define I2S_BCLK GPIO_NUM_38
#define I2S_WS GPIO_NUM_39
#define I2S_DOUT GPIO_NUM_40
#define I2S_MCLK GPIO_NUM_21
#define PA_BIT (1U << 5)
/* Same bounds the decoder side clamps to; used here as defence in depth. */
#define AUDIO_MIN_HZ 8000
#define AUDIO_MAX_HZ 96000

static i2c_master_dev_handle_t codec;
static i2c_master_dev_handle_t expander;
static i2c_master_bus_handle_t i2c_bus;
static i2s_chan_handle_t tx;
static bool ready;
static int16_t last_l;
static int16_t last_r;
static float cursor;
static int stream_hz;
static bool stream_primed;
/* Last failing ES8311 register access, reported by the bring-up log. Lets a NAK
   on the bus be told apart from the codec not being there at all. */
static const char *es_fail_op = "none";
static uint8_t es_fail_reg;
static esp_err_t es_fail_err;

/* The codec shares I2C0 with the touch panel and accelerometer, which the lvgl
   task polls while the media task brings the codec up. The IDF driver serializes
   single transfers, but one can still fail -- a NACKed byte or a bus a slave
   still holds -- and letting that abort the whole bring-up made the 2 s retry
   hit the same window again. Retry a failed access up to ES_I2C_ATTEMPTS times
   and reset the bus first: the reset is what clears a held SDA/SCL or a stuck
   FSM, which a plain retry would keep tripping over. The success path adds
   nothing. */
#define ES_I2C_ATTEMPTS 6

static void es_note_failure(const char *device, const char *op, uint8_t reg, esp_err_t err, int64_t elapsed_us,
                            int attempt)
{
    es_fail_op = op;
    es_fail_reg = reg;
    es_fail_err = err;
    /* A dead bus would otherwise log every access x every attempt; the first few
       lines carry the diagnostic value, the final summary is printed by the
       caller either way. */
    static int logged;
    if (logged < 8) {
        ESP_LOGW(TAG, "%s %s reg 0x%02x: %s after %lld us (attempt %d/%d)", device, op, reg, esp_err_to_name(err),
                 (long long)elapsed_us, attempt, ES_I2C_ATTEMPTS);
    } else if (logged == 8) {
        ESP_LOGW(TAG, "further I2C failure logs suppressed");
    }
    ++logged;
}

/* A retry that succeeds tells a flaky bus apart from a missing device. Log the
   first few per boot only: one bring-up does dozens of accesses, and a bad
   session must not turn into a wall of repeated lines. */
static void es_note_recovery(uint8_t reg, int attempt)
{
    static int logged;
    if (logged >= 3) return;
    ++logged;
    ESP_LOGW(TAG, "I2C retry recovered (reg 0x%02x, attempt %d)", reg, attempt);
}

/* Clear a held SDA/SCL or a stuck FSM before the next attempt:
   i2c_master_bus_reset() runs the driver's bus clear and resets the master FSM,
   which a plain retry would not do. The IDF call does not take the driver's
   internal bus lock, so in theory it can cross a transaction another task has
   already started. That is accepted here: it only runs on the error path,
   board_i2c_lock() is released around it, and the other devices tolerate an
   occasional failed transfer -- the alternative is a slave stuck mid-frame that
   fails every later access. A failed reset is logged: without it the retry
   would just hammer the same bus state. */
static void es_bus_recover(void)
{
    if (!i2c_bus) return;
    const esp_err_t err = i2c_master_bus_reset(i2c_bus);
    if (err != ESP_OK) ESP_LOGW(TAG, "I2C bus reset failed (%s)", esp_err_to_name(err));
    vTaskDelay(pdMS_TO_TICKS(2));
}

/* One transfer attempt. Callers own the shared-bus lock, the retry loop and the
   failure diagnostics. */
static esp_err_t es_write_raw(i2c_master_dev_handle_t dev, const uint8_t *packet, size_t length)
{
    return i2c_master_transmit(dev, packet, length, 100);
}

static esp_err_t es_read_raw(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *value)
{
    return i2c_master_transmit_receive(dev, &reg, 1, value, 1, 100);
}

/* audio_hw_init() holds board_i2c_lock() across the whole codec bring-up so no
   other task's transfer can land between two codec register accesses (that is
   what turned single glitches into a failed bring-up). The per-access helpers
   must then not take the shared (non-recursive) mutex again; outside the
   bring-up the flag is false and every helper locks on its own. */
static bool es_lock_held;

static void es_lock(void)
{
    if (!es_lock_held) board_i2c_lock();
}

static void es_unlock(void)
{
    if (!es_lock_held) board_i2c_unlock();
}

static bool es_write(uint8_t reg, uint8_t value)
{
    uint8_t packet[2] = {reg, value};
    if (!codec) return false;
    for (int attempt = 1; attempt <= ES_I2C_ATTEMPTS; ++attempt) {
        const int64_t started = esp_timer_get_time();
        es_lock();
        const esp_err_t err = es_write_raw(codec, packet, sizeof(packet));
        es_unlock();
        if (err == ESP_OK) {
            if (attempt > 1) es_note_recovery(reg, attempt);
            return true;
        }
        es_note_failure("codec", "write", reg, err, esp_timer_get_time() - started, attempt);
        if (attempt < ES_I2C_ATTEMPTS) es_bus_recover();
    }
    return false;
}

static bool es_read(uint8_t reg, uint8_t *value)
{
    if (!codec) return false;
    for (int attempt = 1; attempt <= ES_I2C_ATTEMPTS; ++attempt) {
        const int64_t started = esp_timer_get_time();
        es_lock();
        const esp_err_t err = es_read_raw(codec, reg, value);
        es_unlock();
        if (err == ESP_OK) {
            if (attempt > 1) es_note_recovery(reg, attempt);
            return true;
        }
        es_note_failure("codec", "read", reg, err, esp_timer_get_time() - started, attempt);
        if (attempt < ES_I2C_ATTEMPTS) es_bus_recover();
    }
    return false;
}

static bool expander_rmw(uint8_t reg, uint8_t set_bits, uint8_t clear_bits)
{
    if (!expander) return false;
    /* Read and write are one sequence on the expander, so retry the whole pair
       rather than the halves separately: a NAK can hit either half, and a write
       that never latched must not be skipped by a retry that only redoes the
       read. One whole sequence runs under one lock hold; the lock is dropped
       before the recovery reset and pause. */
    for (int attempt = 1; attempt <= ES_I2C_ATTEMPTS; ++attempt) {
        uint8_t current = 0;
        const int64_t started = esp_timer_get_time();
        const char *op = "read";
        es_lock();
        esp_err_t err = es_read_raw(expander, reg, &current);
        if (err == ESP_OK) {
            op = "write";
            const uint8_t packet[2] = {reg, (uint8_t)((current | set_bits) & (uint8_t)~clear_bits)};
            // Callers need the write result: a swallowed NAK here used to look like a working PA.
            err = es_write_raw(expander, packet, sizeof(packet));
        }
        es_unlock();
        if (err == ESP_OK) {
            if (attempt > 1) es_note_recovery(reg, attempt);
            return true;
        }
        es_note_failure("expander", op, reg, err, esp_timer_get_time() - started, attempt);
        if (attempt < ES_I2C_ATTEMPTS) es_bus_recover();
    }
    return false;
}

static bool pa_set(bool on)
{
    /* Short-circuits, so a NAK on the first register stops us from hammering the bus. */
    if (!expander_rmw(0x12, PA_BIT, 0)) return false;
    if (!expander_rmw(0x04, 0, PA_BIT)) return false;
    return on ? expander_rmw(0x02, PA_BIT, 0) : expander_rmw(0x02, 0, PA_BIT);
}

static bool es8311_init_44100(void)
{
    uint8_t id_hi = 0, id_lo = 0, regv = 0;
    if (!es_write(0x45, 0x00) || !es_write(0x01, 0x30) || !es_write(0x02, 0x00) || !es_write(0x03, 0x10) ||
        !es_write(0x16, 0x24) || !es_write(0x04, 0x10) || !es_write(0x05, 0x00) || !es_write(0x0B, 0x00) ||
        !es_write(0x0C, 0x00) || !es_write(0x10, 0x1F) || !es_write(0x11, 0x7F) || !es_write(0x00, 0x80)) {
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(80));
    if (!es_read(0x00, &regv)) return false;
    regv &= 0xBF;
    if (!es_write(0x00, regv) || !es_write(0x0D, 0x01) || !es_write(0x01, 0x3F)) return false;
    if (!es_read(0x01, &regv)) return false;
    regv |= 0x80;
    // Slave, clock taken from BCLK (reg 0x01 bit 7). 16-bit stereo BCLK is 32*fs.
    // Reg 0x02 = 0x18 multiplies that by 8, restoring the 256*fs the DAC dividers expect.
    // The MCLK pin still runs, but this board's codec setup does not use it as the source.
    if (!es_write(0x01, regv) || !es_write(0x02, 0x18) || !es_write(0x05, 0x00) || !es_write(0x03, 0x10) ||
        !es_write(0x04, 0x10) || !es_write(0x07, 0x00) || !es_write(0x08, 0xFF) || !es_write(0x06, 0x03) ||
        !es_write(0x09, 0x0C) || !es_write(0x0A, 0x0C)) {
        return false;
    }
    if (!es_read(0x01, &regv)) return false;
    regv &= (uint8_t)~0x40;
    if (!es_write(0x01, regv) || !es_read(0x06, &regv)) return false;
    regv &= (uint8_t)~0x20;
    if (!es_write(0x06, regv) || !es_write(0x14, 0x1A)) return false;
    if (!es_read(0x14, &regv)) return false;
    regv &= (uint8_t)~0x40;
    if (!es_write(0x14, regv) || !es_write(0x12, 0x00) || !es_write(0x13, 0x10) || !es_write(0x0E, 0x02) ||
        !es_write(0x15, 0x40) || !es_write(0x1B, 0x0A) || !es_write(0x1C, 0x6A) || !es_write(0x37, 0x48) ||
        !es_write(0x44, 0x08)) {
        return false;
    }
    es_read(0xFD, &id_hi);
    es_read(0xFE, &id_lo);
    ESP_LOGI(TAG, "ES8311 online, id %02x %02x", id_hi, id_lo);
    return true;
}

static void i2s_release(void)
{
    if (!tx) return;
    // i2s_del_channel() rejects a running channel, so stop it best-effort first.
    i2s_channel_disable(tx);
    if (i2s_del_channel(tx) != ESP_OK) {
        /* Keep the handle: media.c retries init, and dropping it here would leak
           the channel and make the retry try to create a second one. */
        ESP_LOGW(TAG, "I2S channel was not released");
        return;
    }
    tx = NULL;
}

static bool i2s_start(void)
{
    /* A previous attempt that failed to delete its channel keeps the handle, so
       try to drop it again first: i2s_new_channel() would overwrite the pointer
       and leak the old channel. If it still cannot be deleted, fail the retry
       instead of building a second channel. */
    if (tx) {
        i2s_release();
        if (tx) return false;
    }
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.dma_desc_num = 8;
    channel.dma_frame_num = 512;
    channel.auto_clear = true;
    if (i2s_new_channel(&channel, &tx, NULL) != ESP_OK) return false;
    i2s_std_config_t standard = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MEDIA_OUT_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_MCLK,
            .bclk = I2S_BCLK,
            .ws = I2S_WS,
            .dout = I2S_DOUT,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {0},
        },
    };
    standard.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    if (i2s_channel_init_std_mode(tx, &standard) != ESP_OK) {
        i2s_release();
        return false;
    }
    if (i2s_channel_enable(tx) != ESP_OK) {
        i2s_release();
        return false;
    }
    return true;
}

/* One-shot bus check for bring-up diagnostics: log which of the board's devices
   answer. A missing 0x18 points at the codec's power or wiring rather than the
   bus. Only the four known addresses are probed: the full 0x08-0x77 sweep took
   seconds when a wedged bus made every probe time out. */
static void es_i2c_scan(i2c_master_bus_handle_t bus)
{
    static bool scanned;
    if (scanned) return;
    scanned = true;
    const uint8_t known[] = {ES8311_ADDR, 0x19, 0x2e, 0x59};
    char found[sizeof(known) * 4 + 1] = {0};
    size_t used = 0;
    es_lock();
    for (size_t i = 0; i < sizeof(known); ++i) {
        if (i2c_master_probe(bus, known[i], 50) == ESP_OK) {
            used += (size_t)snprintf(found + used, sizeof(found) - used, " %02x", known[i]);
        }
    }
    es_unlock();
    ESP_LOGW(TAG, "I2C probe:%s", found[0] ? found : " (none)");
}

/* The AW9523 keeps its registers across MCU resets, and P1_5 gates VDDA_3V3 for
   the codec and the mic ADC (board_io.c sets it at bring-up). A codec left
   mid-frame by a bus glitch in an earlier session would survive every reboot;
   dropping the rail briefly gives the audio chips a real power-on reset before
   they are configured. */
static void codec_power_cycle(void)
{
    if (!expander_rmw(0x03, 0, 1U << 5)) {
        ESP_LOGW(TAG, "codec rail power-cycle: VDDA_3V3_EN could not be dropped");
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(50));
    if (!expander_rmw(0x03, 1U << 5, 0)) {
        ESP_LOGW(TAG, "codec rail power-cycle: VDDA_3V3_EN could not be restored");
        return;
    }
    ESP_LOGI(TAG, "codec rail power-cycled (VDDA_3V3_EN low 50 ms)");
    /* Let the codec's power-on reset finish before the first register access. */
    vTaskDelay(pdMS_TO_TICKS(100));
}

bool audio_hw_init(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t aw)
{
    expander = aw;
    i2c_bus = bus;
    /* Reentrant: media.c retries a failed bring-up, so the ES8311 device is only
       ever added once. Adding it again on every attempt would leak a handle. */
    if (!codec) {
        const i2c_device_config_t config = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = ES8311_ADDR,
            .scl_speed_hz = 400000,
        };
        if (i2c_master_bus_add_device(bus, &config, &codec) != ESP_OK) {
            ESP_LOGW(TAG, "ES8311 I2C device was not added");
            return false;
        }
    }
    vTaskDelay(pdMS_TO_TICKS(30));
    if (!i2s_start()) {
        ESP_LOGW(TAG, "I2S start failed");
        return false;
    }
    /* Every failure below owns a live I2S channel, so all of them release it:
       otherwise the retry could not create the channel again. The whole codec
       bring-up runs under one lock hold: another task's touch or accelerometer
       transfer landing between two register writes is what turned single glitches
       into a failed bring-up, and the per-access retry cannot see that. */
    board_i2c_lock();
    es_lock_held = true;
    codec_power_cycle();
    const bool codec_ok = es8311_init_44100();
    es_lock_held = false;
    board_i2c_unlock();
    if (!codec_ok) {
        ESP_LOGW(TAG, "Speaker codec init failed (%s reg 0x%02x: %s)", es_fail_op, es_fail_reg,
                 esp_err_to_name(es_fail_err));
        es_i2c_scan(bus);
        i2s_release();
        return false;
    }
    /* One I2C glitch should not cost the session: the expander sometimes needs a beat
       after bus bring-up. A second failure means there is no speaker, so say so once and
       let media.c report "Speaker offline" instead of pretending we are ready. */
    if (!pa_set(true)) {
        vTaskDelay(pdMS_TO_TICKS(20));
        if (!pa_set(true)) {
            ESP_LOGE(TAG, "PA enable failed, speaker unusable");
            i2s_release();
            return false;
        }
    }
    ready = true;
    int16_t silence[128] = {0};
    audio_hw_write(silence, 64, 2, MEDIA_OUT_HZ);
    ESP_LOGI(TAG, "Speaker ready at %d Hz", MEDIA_OUT_HZ);
    return true;
}

bool audio_hw_ok(void) { return ready; }

void audio_hw_set_volume(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (!ready) return;
    es_write(0x32, (uint8_t)((percent * 255) / 100));
    es_write(0x31, percent == 0 ? 0x20 : 0x00);
}

void audio_hw_reset_stream(void)
{
    cursor = 0;
    stream_hz = 0;
    stream_primed = false;
    last_l = last_r = 0;
}

/* Returns false only when nothing reached the DMA ring. A partial write is dropped
   audio rather than an error, but it used to be reported as a full success. */
static bool i2s_push(const int16_t *block, int samples)
{
    const size_t want = (size_t)samples * sizeof(int16_t);
    size_t wrote = 0;
    esp_err_t err = i2s_channel_write(tx, block, want, &wrote, 200);
    if (wrote < want) {
        size_t lost = want - wrote;
        TickType_t now = xTaskGetTickCount();
        static TickType_t last_short_write;
        // Wrap-safe elapsed check: stalling playback would otherwise log every few ms.
        if ((TickType_t)(now - last_short_write) >= pdMS_TO_TICKS(1000)) {
            last_short_write = now;
            ESP_LOGW(TAG, "I2S short write %u/%u bytes, ~%u ms audio dropped", (unsigned)wrote,
                     (unsigned)want, (unsigned)(lost * 1000 / ((uint32_t)MEDIA_OUT_HZ * 4)));
        }
    }
    if (err != ESP_OK && err != ESP_ERR_TIMEOUT) return false;
    // A timeout that moved nothing is a lost slice, not progress.
    if (wrote == 0 && err != ESP_OK) return false;
    return true;
}

/* Called when i2s_push() moved nothing. The resampler state would otherwise stay
   mid-frame, so the next call indexes the block from a stale cursor and starts
   with a wrong last sample: reset it. Callers ignore the return value, so warn
   at most once a second to make a stalled output visible without flooding. */
static bool audio_write_lost(void)
{
    cursor = 0;
    stream_primed = false;
    static int64_t last_warn;
    int64_t now = esp_timer_get_time();
    if (now - last_warn > 1000000) {
        last_warn = now;
        ESP_LOGW(TAG, "I2S output stalled, resampler reset for the next call");
    }
    return false;
}

bool audio_hw_write(const int16_t *pcm, int frames, int channels, int sample_hz)
{
    if (!ready || !pcm || frames <= 0 || channels < 1 || sample_hz <= 0) return false;
    /* Second line of defence after the decoder: the resampler loops frames/step times and
       never yields, so an absurd rate (or 1 Hz from a damaged header) would pin this task
       for seconds. Clamp instead of rejecting, so playback degrades but does not stop. */
    static bool rate_warned;
    if (sample_hz < AUDIO_MIN_HZ || sample_hz > AUDIO_MAX_HZ) {
        int clamped = sample_hz < AUDIO_MIN_HZ ? AUDIO_MIN_HZ : AUDIO_MAX_HZ;
        if (!rate_warned) {
            rate_warned = true;
            ESP_LOGW(TAG, "sample rate %d Hz out of range, clamped to %d Hz", sample_hz, clamped);
        }
        sample_hz = clamped;
    }
    if (stream_hz != sample_hz) {
        stream_hz = sample_hz;
        cursor = 0;
        stream_primed = false;
    }
    const float step = (float)sample_hz / (float)MEDIA_OUT_HZ;
    static int16_t block[2048];
    int filled = 0;
    if (!stream_primed) {
        last_l = pcm[0];
        last_r = channels > 1 ? pcm[1] : pcm[0];
        stream_primed = true;
    }
    while (cursor < (float)frames) {
        int index = (int)cursor;
        float fraction = cursor - (float)index;
        if (index >= frames) break;
        int16_t l1 = pcm[index * channels];
        int16_t r1 = channels > 1 ? pcm[index * channels + 1] : l1;
        int16_t l0 = index == 0 ? last_l : pcm[(index - 1) * channels];
        int16_t r0 = index == 0 ? last_r : (channels > 1 ? pcm[(index - 1) * channels + 1] : l0);
        block[filled++] = (int16_t)(l0 + (int)((l1 - l0) * fraction));
        block[filled++] = (int16_t)(r0 + (int)((r1 - r0) * fraction));
        cursor += step;
        if (filled >= 2048) {
            bool ok = i2s_push(block, filled);
            filled = 0;
            if (!ok) return audio_write_lost();
        }
    }
    last_l = pcm[(frames - 1) * channels];
    last_r = channels > 1 ? pcm[(frames - 1) * channels + 1] : last_l;
    cursor -= (float)frames;
    if (cursor < 0) cursor = 0;
    if (filled <= 0) return true;
    return i2s_push(block, filled) ? true : audio_write_lost();
}
