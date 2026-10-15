#pragma once
#include "driver/i2s_std.h"
/* Publish once, only after successful playback initialization. */
void audio_input_attach(i2s_chan_handle_t channel);
