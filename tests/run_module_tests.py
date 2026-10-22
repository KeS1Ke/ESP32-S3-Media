"""Module lifecycle regressions using production callbacks and queue admission."""
from pathlib import Path
import tempfile
from run_voice_tests import function, run, ROOT


def settings_source():
    source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#define LV_EVENT_VALUE_CHANGED 1
#define LV_EVENT_CLICKED 2
#define LV_STATE_CHECKED 1
#define LV_ANIM_OFF 0
#define ESP_OK 0
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
typedef int esp_err_t;
typedef void lv_obj_t;
typedef struct { int code; bool on; void *data; } lv_event_t;
typedef struct { bool auto_rotate, accent_cyan; uint32_t modules; } settings_t;
static uint32_t ui_modules, ui_active_modules;
static bool ui_auto_rotate, ui_accent_cyan;
static int save_error, restarts, messages, scrolled;
static settings_t saved;
static int lv_event_get_code(lv_event_t *e) { return e->code; }
static void *lv_event_get_user_data(lv_event_t *e) { return e->data; }
static lv_event_t *lv_event_get_target(lv_event_t *e) { return e; }
static bool lv_obj_has_state(lv_event_t *e, int state) { (void)state; return e->on; }
static int settings_store_save_now(const settings_t *s) { saved = *s; return save_error; }
static void ui_set_text(void *label, const char *text) { assert(label && text); ++messages; }
static void lv_obj_scroll_to_view(void *label, int animation) { assert(label); (void)animation; ++scrolled; }
static void esp_restart(void) { ++restarts; }
'''
    for name in ['module_event', 'restart_event']:
        source += '\n' + function('components/ui/src/ui_modules.c', name)
    return source + r'''
int main(void) {
    lv_event_t change = {LV_EVENT_VALUE_CHANGED, true, (void *)(uintptr_t)1};
    ui_modules = ui_active_modules = 0;
    module_event(&change);
    assert(ui_modules == 1 && ui_active_modules == 0);
    change.on = false;
    module_event(&change);
    assert(ui_modules == 0 && ui_active_modules == 0);
    ui_modules = 9;
    lv_event_t restart = {LV_EVENT_CLICKED, false, &messages};
    save_error = 1;
    restart_event(&restart);
    assert(restarts == 0 && messages == 1 && scrolled == 1 && ui_modules == 9);
    save_error = ESP_OK;
    restart_event(&restart);
    assert(restarts == 1 && saved.modules == 9);
    return 0;
}
'''


def admission_source():
    source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include "media_command_queue.h"
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
static int media_ok = 1, command_mux, view_armed = 1, video_active, video_stop;
static bool audio_module_enabled, card_ready = true;
static uint32_t view_epoch;
static media_command_queue_t command_queue;
static bool media_sd_ready(void) { return card_ready; }
static void note_command_dropped(uint32_t n) { (void)n; }
'''
    source += '\n' + function('components/media/src/media.c', 'submit_command')
    return source + r'''
int main(void) {
    media_command_queue_init(&command_queue);
    video_active = 1;
    for (int kind = MEDIA_COMMAND_AUDIO_TOGGLE; kind <= MEDIA_COMMAND_AUDIO_PAUSE; ++kind)
        assert(!submit_command(kind, true));
    assert(command_queue.count == 0 && video_stop == 0);
    assert(submit_command(MEDIA_COMMAND_VIEW_PLAY, false));
    media_command_queue_clear(&command_queue);
    audio_module_enabled = true;
    assert(submit_command(MEDIA_COMMAND_AUDIO_PLAY, true));
    assert(command_queue.count == 1 && video_stop == 1);
    media_ok = 0;
    assert(!submit_command(MEDIA_COMMAND_AUDIO_PLAY, true));
    media_ok = 1; card_ready = false;
    assert(!submit_command(MEDIA_COMMAND_AUDIO_PLAY, true));
    assert(command_queue.count == 1);
    return 0;
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='box3-module-tests-') as directory:
        work = Path(directory)
        for name, source in [('settings', settings_source()), ('admission', admission_source())]:
            path = work / (name + '.c')
            path.write_text(source, encoding='utf-8')
            sources = [path]
            if name == 'admission':
                sources.append(ROOT / 'components/media/src/media_command_queue.c')
            run(work, name, sources, ['components/media/src'])
            print('PASS module ' + name, flush=True)


if __name__ == '__main__':
    main()
