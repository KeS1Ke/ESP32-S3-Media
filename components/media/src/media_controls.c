#include "media.h"
#include "media_internal.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static volatile int volume_percent = 25;
/* The volume slider runs in the LVGL task and must not block it on I2C: it
   stores the target value and raises this flag for the media task to apply. */
static volatile int volume_dirty;

void media_apply_pending_volume(void)
{
    if (__atomic_exchange_n(&volume_dirty, 0, __ATOMIC_ACQ_REL))
        audio_hw_set_volume(__atomic_load_n(&volume_percent, __ATOMIC_ACQUIRE));
}

void media_audio_set_volume(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    /* Nothing here touches I2C: the LVGL callback used to block up to 200 ms on
       the bus, and a dropped write left the slider and the codec out of step.
       The media task applies the value on its next pass. */
    __atomic_store_n(&volume_percent, percent, __ATOMIC_RELEASE);
    __atomic_store_n(&volume_dirty, 1, __ATOMIC_RELEASE);
}

int media_audio_volume(void) { return __atomic_load_n(&volume_percent, __ATOMIC_ACQUIRE); }

bool media_video_wait_pause(video_target_t *target, int64_t *origin)
{
    if (!__atomic_load_n(target->pause, __ATOMIC_ACQUIRE)) {
        media_apply_pending_volume();
        return !__atomic_load_n(target->stop, __ATOMIC_ACQUIRE);
    }
    /* A paused video has to stop feeding the speaker as promptly as paused music
       does; the PCM buffered for its audio track stays put and resumes with it. */
    const int64_t started = esp_timer_get_time();
    audio_hw_set_active(false);
    while (__atomic_load_n(target->pause, __ATOMIC_ACQUIRE) && !__atomic_load_n(target->stop, __ATOMIC_ACQUIRE)) {
        media_apply_pending_volume();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    const bool stopped = __atomic_load_n(target->stop, __ATOMIC_ACQUIRE) != 0;
    if (!stopped) audio_hw_set_active(true);
    /* Include codec/I2C work, not only sleeps, in the paused interval. */
    *origin += esp_timer_get_time() - started;
    return !stopped;
}
