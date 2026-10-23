#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#define AI_TEXT_MAX 512
#define AI_REPLY_MAX 256
#define AI_URL_MAX 256
#define AI_MODEL_MAX 64
#define AI_KEY_MAX 256
#define AI_DEFAULT_URL "https://opencode.ai/inference/go/openai/v1/chat/completions"
#define AI_DEFAULT_MODEL "glm-5.3-flash"
typedef struct {
    char endpoint[AI_URL_MAX], model[AI_MODEL_MAX], key[AI_KEY_MAX+1];
    char asr_endpoint[AI_URL_MAX], asr_model[AI_MODEL_MAX], asr_key[AI_KEY_MAX+1];
} ai_config_t;
typedef enum { AI_IDLE, AI_RECORDING, AI_TRANSCRIBING, AI_THINKING, AI_DONE, AI_ERROR, AI_CANCELLING } ai_phase_t;
typedef struct {
    bool busy, has_key, has_asr_key;
    ai_phase_t phase;
    uint32_t sequence;
    int http_status;
    esp_err_t error;
    char transcript[AI_TEXT_MAX+1], reply[AI_REPLY_MAX+1];
} ai_status_t;
/* Init after NVS. No mic, task or network until an explicit request. */
esp_err_t ai_control_init(void);
/* Copies public config only: keys are always zeroed in out. */
void ai_control_snapshot(ai_status_t *out, ai_config_t *public_config);
/* Empty keys retain the saved key only when its endpoint is unchanged. */
esp_err_t ai_control_configure(const ai_config_t *config);
esp_err_t ai_control_clear(void);
/* NULL records up to 8 seconds from the board mic; text is an optional fallback. */
esp_err_t ai_control_submit(const char *text);
void ai_control_stop_recording(void);
void ai_control_cancel(void);
const char *ai_control_phase_text(ai_phase_t phase);
