#include "voice_control.h"
#include "voice_pcm.h"
#include "voice_policy.h"
#include "voice_model.h"
#include "resource_guard.h"
#include "esp_partition.h"
#include "audio_input.h"
#include "media.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"
#include "model_path.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <math.h>

static SemaphoreHandle_t lock;
static TaskHandle_t worker;
static voice_status_t status;
static uint32_t generation;
static bool capture_claimed;

static bool current(uint32_t session)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    bool active = status.enabled && session == generation;
    xSemaphoreGive(lock);
    return active;
}

static void publish(uint32_t session, voice_state_t state, esp_err_t error)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (session == generation) {
        status.state = state;
        status.error = error;
        if (error != ESP_OK) status.enabled = false;
    }
    xSemaphoreGive(lock);
}

static bool dispatch(uint32_t session, int id)
{
    static const media_audio_action_t actions[] = {
        MEDIA_AUDIO_PLAY, MEDIA_AUDIO_PAUSE, MEDIA_AUDIO_NEXT, MEDIA_AUDIO_PREV
    };
    if (id < 1 || id > 4) return false;
    /* Linearize off and submission: once disable returns, no new command from
       this session can enter the FIFO. Already accepted media commands finish. */
    xSemaphoreTake(lock, portMAX_DELAY);
    bool accepted = status.enabled && generation == session &&
                    media_audio_control(actions[id - 1]);
    if (accepted) status.last_command = id;
    xSemaphoreGive(lock);
    return accepted;
}

/* Only the worker touches the ADC. A failed shutdown invalidates every
   requested session so neither a stale result nor a rapid on/off hides it. */
static esp_err_t stop_input(void)
{
    esp_err_t err = audio_input_stop();
    if (err != ESP_OK) {
        xSemaphoreTake(lock, portMAX_DELAY);
        ++generation;
        status.enabled = false;
        status.state = VOICE_ERROR;
        status.error = err;
        xSemaphoreGive(lock);
    }
    return err;
}

static void finish_stop(uint32_t session)
{
    esp_err_t err = stop_input();
    if (err == ESP_OK) publish(session, VOICE_OFF, ESP_OK);
}

static esp_err_t listen(uint32_t session)
{
    esp_err_t err = ESP_FAIL;
    const esp_partition_t *partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "model");
    if (!partition) return ESP_ERR_NOT_FOUND;
    const void *mapped = NULL;
    esp_partition_mmap_handle_t mapping;
    err = esp_partition_mmap(partition, 0, partition->size, ESP_PARTITION_MMAP_DATA, &mapped, &mapping);
    if (err != ESP_OK) return err;
    if (!voice_model_valid(mapped, partition->size)) {
        esp_partition_munmap(mapping);
        return ESP_ERR_INVALID_SIZE;
    }
    err = resource_guard_begin(RESOURCE_VOICE);
    if (err != ESP_OK) { esp_partition_munmap(mapping); return err; }
    bool admission = true;
    err = ESP_FAIL;
    srmodel_list_t *models = srmodel_load(mapped);
    const esp_mn_iface_t *mn = NULL;
    model_iface_data_t *model = NULL;
    int16_t *input = NULL, *chunk = NULL;
    bool commands = false;
    if (!models) goto done;
    resource_guard_log("voice directory loaded");
    char *name = esp_srmodel_filter(models, "mn6_cn", NULL);
    if (!name) { err = ESP_ERR_NOT_FOUND; goto done; }
    mn = esp_mn_handle_from_name(name);
    if (!mn) goto done;
    if (!current(session)) { err = ESP_OK; goto done; }
    model = mn->create(name, 3000);
    if (!model) { err = ESP_ERR_NO_MEM; goto done; }
    resource_guard_log("voice model created");
    if (mn->get_samp_rate(model) != 16000) goto done;
    int count = mn->get_samp_chunksize(model);
    if (count <= 0 || count > 4096) goto done;
    /* DIAG: try setting the threshold before the FST is rebuilt, in case the
       command FST bakes per-phrase thresholds at update time. */
    int diag_thr_pre = mn->set_det_threshold(model, 0.05f);
    ESP_LOGI("voice_diag", "det_threshold_pre=0.05 ret=%d", diag_thr_pre);
    if (esp_mn_commands_alloc(mn, model) != ESP_OK) goto done;
    commands = true;
    /* MultiNet6 Chinese vocabulary uses space-separated pinyin, no tones. */
    const char *phrases[] = {"bo fang", "zan ting", "xia yi shou", "shang yi shou"};
    for (int i = 0; i < 4; ++i) {
        if (esp_mn_commands_add(i + 1, phrases[i]) != ESP_OK) goto done;
    }
    if (esp_mn_commands_update() != NULL) goto done;
    resource_guard_log("voice commands ready");
    /* DIAG: verify the runtime FST actually contains the four phrases. */
    ESP_LOGI("voice_diag", "config rate=%d chunk=%d lang=%s",
             mn->get_samp_rate(model), count, mn->get_language(model));
    esp_mn_commands_print();
    esp_mn_active_commands_print();
    /* DIAG: drop the trigger threshold so the real probabilities show up even
       if they are low; voice_candidate_valid still applies VOICE_MIN_PROBABILITY. */
    int diag_thr = mn->set_det_threshold(model, 0.05f);
    ESP_LOGI("voice_diag", "det_threshold=0.05 ret=%d", diag_thr);
    /* i2s_channel_read copies from its internal DMA ring; this destination does
       not need DMA/internal capabilities. Keep scarce internal RAM for drivers. */
    input = heap_caps_malloc(512 * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    chunk = heap_caps_malloc((size_t)count * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!input || !chunk) { err = ESP_ERR_NO_MEM; goto done; }
    if (!current(session)) { err = ESP_OK; goto done; }
    err = audio_input_start();
    if (err != ESP_OK) goto done;
    resource_guard_end();
    admission = false;
    publish(session, VOICE_LISTENING, ESP_OK);
    voice_pcm_t resampler = {0};
    int used = 0, failures = 0;
    int64_t last = -1;
    int64_t diag_start = esp_timer_get_time(), diag_detect = 0;
    unsigned diag_frames = 0;
    int diag_peak[2] = {0};
    int64_t diag_sq = 0;
    unsigned diag_n = 0;
    /* Drop startup ADC/DMA settling data; never feed a previous session. */
    size_t settle = 4410;
    while (current(session)) {
        size_t frames = 0;
        err = audio_input_read(input, 512, &frames);
        if (err != ESP_OK && err != ESP_ERR_TIMEOUT) break;
        if (frames == 0) {
            if (++failures >= 10) { err = ESP_ERR_TIMEOUT; break; }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        failures = 0;
        err = ESP_OK;
        diag_frames += frames;
        for (size_t i = 0; i < frames * 2; ++i) {
            int amplitude = abs((int)input[i]);
            if (amplitude > diag_peak[i % 2]) diag_peak[i % 2] = amplitude;
            if ((i & 1) == 0) {
                int32_t v = input[i];
                diag_sq += (int64_t)v * v;
                ++diag_n;
            }
        }
        if (esp_timer_get_time() - diag_start >= 2000000) {
            ESP_LOGI("voice_diag", "frames=%u elapsed=%lld peak L/R=%d/%d rms_L=%.0f inference_us=%lld",
                     diag_frames, esp_timer_get_time() - diag_start,
                     diag_peak[0], diag_peak[1],
                     diag_n ? sqrtf((float)(diag_sq / diag_n)) : 0.0f, diag_detect);
            diag_start = esp_timer_get_time();
            diag_frames = 0; diag_peak[0] = diag_peak[1] = 0; diag_detect = 0;
            diag_sq = 0; diag_n = 0;
        }
        for (size_t i = 0; i < frames; ++i) {
            if (settle) { --settle; continue; }
            if (!voice_pcm_push(&resampler, input[i * 2], &chunk[used])) continue;
            if (++used != count) continue;
            used = 0;
            if (!current(session)) break;
            int64_t detect_start = esp_timer_get_time();
            esp_mn_state_t detected = mn->detect(model, chunk);
            diag_detect += esp_timer_get_time() - detect_start;
            if (detected == ESP_MN_STATE_DETECTED) {
                esp_mn_results_t *results = mn->get_results(model);
                if (results && results->num > 0)
                    ESP_LOGI("voice_diag", "candidate=%d probability=%.3f", results->command_id[0], results->prob[0]);
                int64_t now = esp_timer_get_time();
                if (results && results->num > 0 &&
                    voice_candidate_valid(results->command_id[0], results->prob[0], now, last)) {
                    if (dispatch(session, results->command_id[0])) last = now;
                }
                mn->clean(model);
            } else if (detected == ESP_MN_STATE_TIMEOUT) {
                esp_mn_results_t *results = mn->get_results(model);
                if (results) ESP_LOGI("voice_diag", "timeout num=%d id=%d probability=%.3f text=%s",
                    results->num, results->command_id[0], results->prob[0], results->string);
                mn->clean(model);
            }
        }
    }
    if (!current(session)) err = ESP_OK;
done:
    {
        esp_err_t stop = stop_input();
        if (stop != ESP_OK) err = stop;
    }
    free(chunk);
    free(input);
    if (commands) esp_mn_commands_free();
    if (model) mn->destroy(model);
    if (models) esp_srmodel_deinit(models);
    esp_partition_munmap(mapping);
    if (admission) resource_guard_end();
    resource_guard_log("voice model released");
    return err;
}

static bool retire_if_idle(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    bool idle = !status.enabled && status.state != VOICE_STOPPING;
    if (idle) worker = NULL;
    xSemaphoreGive(lock);
    return idle;
}

static void voice_worker(void *arg)
{
    (void)arg;
    for (;;) {
        xSemaphoreTake(lock, portMAX_DELAY);
        uint32_t session = generation;
        bool enabled = status.enabled;
        bool stopping = status.state == VOICE_STOPPING;
        xSemaphoreGive(lock);
        if (!enabled) {
            if (stopping) finish_stop(session);
            if (retire_if_idle()) {
                resource_guard_log("voice worker retiring");
                vTaskDelete(NULL); /* Idle task reclaims the dynamically allocated stack. */
                return;
            }
            continue;
        }
        publish(session, VOICE_STARTING, ESP_OK);
        esp_err_t err = listen(session);
        publish(session, err == ESP_OK ? VOICE_OFF : VOICE_ERROR, err);
    }
}

esp_err_t voice_control_init(void)
{
    if (lock) return ESP_OK;
    esp_err_t err = resource_guard_init();
    if (err != ESP_OK) return err;
    lock = xSemaphoreCreateMutex();
    return lock ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t voice_control_enable(bool enabled)
{
    if (!lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (enabled && capture_claimed) { xSemaphoreGive(lock); return ESP_ERR_INVALID_STATE; }
    if (status.enabled != enabled || status.state == VOICE_ERROR) {
        ++generation;
        status.enabled = enabled;
        status.state = enabled ? VOICE_STARTING : VOICE_STOPPING;
        status.last_command = 0;
        status.error = ESP_OK;
    }
    esp_err_t err = ESP_OK;
    if (!worker && (status.enabled || status.state == VOICE_STOPPING)) {
        if (xTaskCreate(voice_worker, "voice", 8192, NULL, 4, &worker) != pdPASS) {
            worker = NULL;
            status.enabled = false;
            status.state = VOICE_ERROR;
            status.error = err = ESP_ERR_NO_MEM;
        }
    }
    /* Notify under lock: an idle worker cannot retire between lookup/notify. */
    if (worker) xTaskNotifyGive(worker);
    xSemaphoreGive(lock);
    return err;
}

void voice_control_status(voice_status_t *out)
{
    if (!out) return;
    if (!lock) { *out = (voice_status_t){.state = VOICE_ERROR, .error = ESP_ERR_INVALID_STATE}; return; }
    xSemaphoreTake(lock, portMAX_DELAY);
    *out = status;
    xSemaphoreGive(lock);
}

const char *voice_control_state_text(voice_state_t state)
{
    switch (state) {
    case VOICE_OFF: return "Mic off";
    case VOICE_STARTING: return "Starting...";
    case VOICE_LISTENING: return "Listening";
    case VOICE_STOPPING: return "Stopping...";
    case VOICE_ERROR: return "Voice error - retry";
    }
    return "Voice error";
}

bool voice_control_capture_claim(void)
{
    if (!lock) return false;
    xSemaphoreTake(lock,portMAX_DELAY);
    bool ok=!capture_claimed && !worker && !status.enabled && status.state==VOICE_OFF;
    if (ok) capture_claimed=true;
    xSemaphoreGive(lock);return ok;
}
void voice_control_capture_release(void)
{
    if (!lock) return;
    xSemaphoreTake(lock,portMAX_DELAY);capture_claimed=false;xSemaphoreGive(lock);
}
