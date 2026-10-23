#pragma once
#include <stdbool.h>
#include "esp_err.h"

typedef enum {
    VOICE_OFF, VOICE_STARTING, VOICE_LISTENING, VOICE_STOPPING, VOICE_ERROR
} voice_state_t;
typedef struct {
    bool enabled;             /* requested state; false on startup and failure */
    voice_state_t state;      /* OFF means capture and model cleanup completed */
    int last_command;         /* 1 play, 2 pause, 3 next, 4 previous; 0 none */
    esp_err_t error;
} voice_status_t;

/* Call once before UI startup. No microphone/model is opened by init. */
esp_err_t voice_control_init(void);
/* Nonblocking, thread safe. Off prevents further command submission immediately;
   worker teardown follows. Rapid off/on changes always start a new session. */
esp_err_t voice_control_enable(bool enabled);
void voice_control_status(voice_status_t *out);
const char *voice_control_state_text(voice_state_t state);

/* Exclusive board microphone lease for on-demand cloud ASR. Offline recognizer
   must be fully stopped; enabling it while leased is rejected. */
bool voice_control_capture_claim(void);
void voice_control_capture_release(void);
