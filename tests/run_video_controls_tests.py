"""Production video-key and live-volume regressions; Python 3 + C17 compiler."""
from pathlib import Path
import tempfile
from run_voice_tests import function, run


def source():
    text = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#define BOARD_KEY_K0 0
#define BOARD_KEY_K1 1
#define BOARD_KEY_K2 2
#define BOARD_KEY_MASK(k) (1u << (k))
#define UI_KEY_LONG_US 400000
#define pdMS_TO_TICKS(ms) (ms)
static int toggles, steps, hw_volume, hw_writes;
static int64_t clock_us;
static bool selecting;
static volatile int volume_percent = 25, volume_dirty;
static void media_view_play_toggle(void) { ++toggles; }
static void media_view_step(int direction) { steps += direction; }
static void ui_video_show_controls(bool value) { selecting = value; }
static void audio_hw_set_volume(int value) { hw_volume = value; ++hw_writes; clock_us += 1000; }
'''
    for name in ['media_apply_pending_volume', 'media_audio_set_volume', 'media_audio_volume']:
        text += '\n' + function('components/media/src/media.c', name)
    text += '\n' + function('components/ui/src/ui_shell.c', 'keys_video')
    text += r'''
typedef struct { volatile int *pause, *stop; } video_target_t;
static volatile int paused, stopped;
static int delays;
static bool output_active;
static int64_t esp_timer_get_time(void) { return clock_us; }
static void audio_hw_set_active(bool value) { output_active = value; }
static void vTaskDelay(int ms) {
    clock_us += ms * 1000;
    if (++delays == 1) media_audio_set_volume(47);
    else paused = 0;
}
'''
    text += '\n' + function('components/media/src/video.c', 'wait_pause')
    return text + r'''
int main(void) {
    /* Short K0 fires on release only. */
    keys_video(1, 0, 1, 0, true); assert(toggles == 0);
    keys_video(0, 1, 0, 100000, true); assert(toggles == 1);
    /* A single held modifier supports repeated, distinct file presses. */
    keys_video(1, 0, 1, 1000000, true);
    keys_video(0, 0, 1, 1400000, true); assert(selecting);
    selecting = false; /* Orientation rebuild resets only the HUD. */
    keys_video(0, 0, 1, 1405000, true); assert(selecting);
    keys_video(2, 0, 3, 1410000, true); assert(steps == -1);
    keys_video(0, 2, 1, 1450000, true);
    keys_video(4, 0, 5, 1460000, true); assert(steps == 0);
    keys_video(0, 5, 0, 1500000, true); assert(toggles == 1 && !selecting);
    assert(media_audio_volume() == 25);
    /* Long-only release and premature chords cannot pause or change volume. */
    keys_video(1, 0, 1, 2000000, true);
    keys_video(0, 1, 0, 2400000, true); assert(toggles == 1);
    keys_video(3, 0, 3, 3000000, true);
    keys_video(0, 3, 0, 3100000, true);
    assert(toggles == 1 && steps == 0 && media_audio_volume() == 25);
    /* Releasing K0 in the same poll as K1 must not become volume-down. */
    keys_video(1, 0, 1, 4000000, true);
    keys_video(2, 1, 2, 4050000, true);
    assert(toggles == 1 && media_audio_volume() == 25);
    /* Volume uses press edges, one 5% step, with real setter clamping. */
    keys_video(2, 0, 2, 5000000, true); assert(media_audio_volume() == 20);
    keys_video(0, 0, 2, 5600000, true); assert(media_audio_volume() == 20);
    keys_video(4, 2, 4, 5700000, true); assert(media_audio_volume() == 25);
    media_audio_set_volume(98);
    keys_video(4, 0, 4, 5800000, true); assert(media_audio_volume() == 100);
    media_audio_set_volume(2);
    keys_video(2, 0, 2, 5900000, true); assert(media_audio_volume() == 0);
    /* Leaving the page cancels armed input; entering with a held key is inert. */
    keys_video(1, 0, 1, 6000000, true);
    keys_video(0, 0, 1, 6050000, false);
    keys_video(0, 1, 0, 6100000, true); assert(toggles == 1);
    keys_video(2, 0, 3, 6200000, true); assert(media_audio_volume() == 0);
    keys_video(0, 3, 0, 6250000, true);
    /* Both side keys are ignored instead of selecting two files. */
    keys_video(6, 0, 6, 6300000, true); assert(steps == 0 && media_audio_volume() == 0);
    /* Pending hardware volume is serviced while running and while paused. */
    video_target_t target = {&paused, &stopped};
    int64_t origin = 0;
    media_audio_set_volume(35);
    assert(wait_pause(&target, &origin)); assert(hw_volume == 35);
    int before = hw_writes;
    assert(wait_pause(&target, &origin)); assert(hw_writes == before);
    paused = 1;
    assert(wait_pause(&target, &origin));
    assert(hw_volume == 47 && output_active && origin == 41000);
    stopped = 1;
    assert(!wait_pause(&target, &origin));
    return 0;
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='box3-video-controls-') as directory:
        work = Path(directory)
        path = work / 'controls.c'
        path.write_text(source(), encoding='utf-8')
        run(work, 'controls', [path])
        print('PASS video chords, volume admission and playback/pause volume updates')


if __name__ == '__main__':
    main()
