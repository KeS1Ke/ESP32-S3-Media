#pragma once
#include <stdbool.h>
#include <stdint.h>

#define UI_KEY_LONG_US 400000
void ui_video_keys_tick(uint32_t down, uint32_t up, uint32_t level, int64_t now, bool active);
void ui_video_show_controls(bool selecting);
