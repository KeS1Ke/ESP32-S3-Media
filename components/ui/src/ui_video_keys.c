#include "ui_video_keys.h"
#include "board_keys.h"
#include "media.h"

/* Video owns its chord state: K0 is deferred until release, and a chord can
   never leak a short press or a volume change, even before the hold threshold. */
void ui_video_keys_tick(uint32_t down, uint32_t up, uint32_t level, int64_t now, bool active)
{
    static bool armed, held, chord;
    static int64_t down_us;
    const uint32_t k0 = BOARD_KEY_MASK(BOARD_KEY_K0);
    const uint32_t k1 = BOARD_KEY_MASK(BOARD_KEY_K1);
    const uint32_t k2 = BOARD_KEY_MASK(BOARD_KEY_K2);
    if (!active) {
        armed = held = chord = false;
        return;
    }
    if (down & k0) {
        armed = true;
        held = chord = false;
        down_us = now;
    }
    if (armed && (level & k0) && now - down_us >= UI_KEY_LONG_US) {
        held = true;
        ui_video_show_controls(true);
    }
    const uint32_t sides = down & (k1 | k2);
    if (sides) {
        const bool modifier = armed || ((level | down | up) & k0);
        const int direction = sides == k1 ? -1 : sides == k2 ? 1 : 0;
        if (modifier) {
            chord = true;
            if (armed && held && (level & k0) && direction) media_view_step(direction);
            ui_video_show_controls(held);
        } else if (direction) {
            media_audio_set_volume(media_audio_volume() + direction * 5);
            ui_video_show_controls(false);
        }
    }
    if (armed && ((up & k0) || !(level & k0))) {
        if (!chord && !held && now - down_us < UI_KEY_LONG_US) media_view_play_toggle();
        armed = held = chord = false;
        ui_video_show_controls(false);
    }
}

