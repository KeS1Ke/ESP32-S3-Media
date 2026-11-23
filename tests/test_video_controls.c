#include "media.h"
#include "media_internal.h"
#include "ui_video_keys.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include <assert.h>

static int toggles, steps, hw_volume, hw_writes;
static int64_t clock_us;
static bool selecting;
static volatile int paused, stopped;
static int delays;
static bool output_active;

void media_view_play_toggle(void) { ++toggles; }
void media_view_step(int direction) { steps += direction; }
void ui_video_show_controls(bool value) { selecting = value; }
void audio_hw_set_volume(int value) { hw_volume = value; ++hw_writes; clock_us += 1000; }
int64_t esp_timer_get_time(void) { return clock_us; }
void audio_hw_set_active(bool value) { output_active = value; }

void vTaskDelay(TickType_t ms)
{
    clock_us += ms * 1000;
    ++delays;
    if (delays == 1) media_audio_set_volume(47);
    else if (delays == 2) paused = 0;
    else stopped = 1;
}

int main(void) {
    /* Short K0 fires on release only. */
    ui_video_keys_tick(1, 0, 1, 0, true); assert(toggles == 0);
    ui_video_keys_tick(0, 1, 0, 100000, true); assert(toggles == 1);
    /* A single held modifier supports repeated, distinct file presses. */
    ui_video_keys_tick(1, 0, 1, 1000000, true);
    ui_video_keys_tick(0, 0, 1, 1400000, true); assert(selecting);
    selecting = false; /* Orientation rebuild resets only the HUD. */
    ui_video_keys_tick(0, 0, 1, 1405000, true); assert(selecting);
    ui_video_keys_tick(2, 0, 3, 1410000, true); assert(steps == -1);
    ui_video_keys_tick(0, 2, 1, 1450000, true);
    ui_video_keys_tick(4, 0, 5, 1460000, true); assert(steps == 0);
    ui_video_keys_tick(0, 5, 0, 1500000, true); assert(toggles == 1 && !selecting);
    assert(media_audio_volume() == 25);
    /* Long-only release and premature chords cannot pause or change volume. */
    ui_video_keys_tick(1, 0, 1, 2000000, true);
    ui_video_keys_tick(0, 1, 0, 2400000, true); assert(toggles == 1);
    ui_video_keys_tick(3, 0, 3, 3000000, true);
    ui_video_keys_tick(0, 3, 0, 3100000, true);
    assert(toggles == 1 && steps == 0 && media_audio_volume() == 25);
    /* Releasing K0 in the same poll as K1 must not become volume-down. */
    ui_video_keys_tick(1, 0, 1, 4000000, true);
    ui_video_keys_tick(2, 1, 2, 4050000, true);
    assert(toggles == 1 && media_audio_volume() == 25);
    /* Volume uses press edges, one 5% step, with real setter clamping. */
    ui_video_keys_tick(2, 0, 2, 5000000, true); assert(media_audio_volume() == 20);
    ui_video_keys_tick(0, 0, 2, 5600000, true); assert(media_audio_volume() == 20);
    ui_video_keys_tick(4, 2, 4, 5700000, true); assert(media_audio_volume() == 25);
    media_audio_set_volume(98);
    ui_video_keys_tick(4, 0, 4, 5800000, true); assert(media_audio_volume() == 100);
    media_audio_set_volume(2);
    ui_video_keys_tick(2, 0, 2, 5900000, true); assert(media_audio_volume() == 0);
    /* Leaving the page cancels armed input; entering with a held key is inert. */
    ui_video_keys_tick(1, 0, 1, 6000000, true);
    ui_video_keys_tick(0, 0, 1, 6050000, false);
    ui_video_keys_tick(0, 1, 0, 6100000, true); assert(toggles == 1);
    ui_video_keys_tick(2, 0, 3, 6200000, true); assert(media_audio_volume() == 0);
    ui_video_keys_tick(0, 3, 0, 6250000, true);
    /* Both side keys are ignored instead of selecting two files. */
    ui_video_keys_tick(6, 0, 6, 6300000, true); assert(steps == 0 && media_audio_volume() == 0);
    /* Pending hardware volume is serviced while running and while paused. */
    video_target_t target = {.pause = &paused, .stop = &stopped};
    int64_t origin = 0;
    media_audio_set_volume(35);
    assert(media_video_wait_pause(&target, &origin)); assert(hw_volume == 35);
    int before = hw_writes;
    assert(media_video_wait_pause(&target, &origin)); assert(hw_writes == before);
    paused = 1;
    assert(media_video_wait_pause(&target, &origin));
    assert(hw_volume == 47 && output_active && origin == 41000);
    /* Stopping while paused must not re-enable speaker output on exit. */
    paused = 1;
    assert(!media_video_wait_pause(&target, &origin));
    assert(!output_active);
    output_active = true;
    assert(!media_video_wait_pause(&target, &origin));
    assert(!output_active);
    return 0;
}
