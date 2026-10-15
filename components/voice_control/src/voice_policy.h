#pragma once
#include <stdbool.h>
#include <stdint.h>
#define VOICE_MIN_PROBABILITY 0.80f
#define VOICE_COOLDOWN_US 1200000
/* Command IDs are shared with MultiNet registration. No toggle command. */
bool voice_candidate_valid(int id, float probability, int64_t now, int64_t last);
