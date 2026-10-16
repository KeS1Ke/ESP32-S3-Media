#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/* Single consumer: voice worker. Playback owns I2S0 and keeps its 44.1 kHz
   clocks running even while paused. Start never resets the shared codec rail. */
esp_err_t audio_input_start(void);
esp_err_t audio_input_read(int16_t *stereo, size_t frames, size_t *out_frames);
esp_err_t audio_input_stop(void);
