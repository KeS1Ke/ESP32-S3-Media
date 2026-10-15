#include "voice_policy.h"
bool voice_candidate_valid(int id, float probability, int64_t now, int64_t last)
{
    return id >= 1 && id <= 4 && probability >= VOICE_MIN_PROBABILITY &&
           probability <= 1.0f && now >= 0 &&
           (last < 0 || (now >= last && now - last >= VOICE_COOLDOWN_US));
}
