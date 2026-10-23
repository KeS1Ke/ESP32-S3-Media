"""Host-only regressions. Requires Python 3 and a C17 compiler; no ESP-IDF."""
from pathlib import Path
import os
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CC = os.environ.get('CC', 'cc')


def function(path, name):
    source = (ROOT / path).read_text()
    match = re.search(r'^([A-Za-z_][\w *]*\b)' + re.escape(name) + r'\([^;{}]*\)\s*\{', source, re.M)
    if not match:
        raise ValueError('Function definition not found: ' + name)
    start = match.start()
    pos = match.end() - 1
    brace = match.end() - 1
    depth, end = 1, brace + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


def run(work, name, sources, includes=()):
    binary = work / name
    subprocess.run([CC, '-std=c17', '-Wall', '-Wextra', '-Werror',
                    *['-I' + str(ROOT / p) for p in includes],
                    *[str(p) for p in sources], '-lm', '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)


def lifecycle_source():
    # Real lifecycle functions, with synchronous mutex/task/queue stubs.
    # The assertions below exercise interleavings at the session boundaries.
    source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_NO_MEM 2
#define pdPASS 1
#define portMAX_DELAY 0
static int held;
static int lock = 1;
static void *worker = (void *)1;
static void xSemaphoreTake(int handle, int timeout) { (void)handle; (void)timeout; assert(!held); held = 1; }
static void xSemaphoreGive(int handle) { (void)handle; assert(held); held = 0; }
static void xTaskNotifyGive(void *handle) { (void)handle; assert(held); }
static bool create_ok = true;
static void voice_worker(void *arg) { (void)arg; }
static int xTaskCreate(void (*fn)(void *), const char *name, int size, void *arg, int priority, void **handle)
{ (void)fn; (void)name; (void)size; (void)arg; (void)priority; assert(held); if (!create_ok) return 0; *handle=(void *)1; return pdPASS; }
typedef enum { VOICE_OFF, VOICE_STARTING, VOICE_LISTENING, VOICE_STOPPING, VOICE_ERROR } voice_state_t;
typedef struct { bool enabled; voice_state_t state; int last_command; esp_err_t error; } voice_status_t;
typedef enum { MEDIA_AUDIO_PLAY, MEDIA_AUDIO_PAUSE, MEDIA_AUDIO_NEXT, MEDIA_AUDIO_PREV } media_audio_action_t;
static voice_status_t status;
static uint32_t generation;
static bool capture_claimed;
static int stop_result, stop_calls;
static esp_err_t audio_input_stop(void) { assert(!held); ++stop_calls; return stop_result; }
static int submitted;
static media_audio_action_t action;
static bool queue_ok = true;
static bool media_audio_control(media_audio_action_t value) { assert(held); if (!queue_ok) return false; action=value; ++submitted; return true; }
'''
    for name in ['current', 'publish', 'stop_input', 'finish_stop', 'dispatch', 'retire_if_idle', 'voice_control_enable', 'voice_control_status', 'voice_control_capture_claim', 'voice_control_capture_release']:
        source += '\n' + function('components/voice_control/src/voice_control.c', name)
    return source + r'''
int main(void) {
    voice_status_t snapshot;
    voice_control_status(&snapshot);
    assert(!snapshot.enabled && snapshot.state == VOICE_OFF);
    assert(!dispatch(0, 1) && submitted == 0);
    assert(voice_control_enable(true) == ESP_OK);
    uint32_t first = generation;
    assert(current(first));
    publish(first, VOICE_LISTENING, ESP_OK);
    assert(dispatch(first, 1) && action == MEDIA_AUDIO_PLAY);
    assert(dispatch(first, 2) && action == MEDIA_AUDIO_PAUSE);
    assert(dispatch(first, 3) && action == MEDIA_AUDIO_NEXT);
    assert(dispatch(first, 4) && action == MEDIA_AUDIO_PREV);
    assert(!dispatch(first, 0) && !dispatch(first, 5) && submitted == 4);
    queue_ok = false;
    assert(!dispatch(first, 1) && submitted == 4 && status.last_command == 4);
    queue_ok = true;
    assert(voice_control_enable(false) == ESP_OK);
    assert(!current(first) && status.state == VOICE_STOPPING);
    assert(!dispatch(first, 3) && submitted == 4);
    assert(voice_control_enable(true) == ESP_OK);
    uint32_t second = generation;
    assert(second != first && current(second));
    publish(first, VOICE_ERROR, 123); /* stale init/recognition result */
    assert(status.enabled && status.state == VOICE_STARTING && status.error == ESP_OK);
    assert(!dispatch(first, 3) && submitted == 4);
    publish(second, VOICE_ERROR, 123);
    assert(!status.enabled && status.error == 123);
    assert(!dispatch(second, 3));
    assert(voice_control_enable(true) == ESP_OK);
    assert(generation != second && status.error == ESP_OK);
    assert(dispatch(generation, 1));
    /* A failed shutdown remains an error until an actual retry succeeds. */
    voice_control_enable(false);
    stop_result = 123;
    finish_stop(generation);
    assert(stop_calls == 1 && status.state == VOICE_ERROR && status.error == 123);
    voice_control_enable(false);
    assert(status.state == VOICE_STOPPING);
    finish_stop(generation);
    assert(stop_calls == 2 && status.state == VOICE_ERROR);
    voice_control_enable(false);
    stop_result = ESP_OK;
    finish_stop(generation);
    assert(stop_calls == 3 && status.state == VOICE_OFF && status.error == ESP_OK);
    uint32_t stopped = generation;
    voice_control_enable(true);
    finish_stop(stopped);
    assert(status.enabled && status.state == VOICE_STARTING);
    assert(!retire_if_idle());
    voice_control_enable(false);finish_stop(generation);
    assert(retire_if_idle() && worker == 0);
    assert(voice_control_capture_claim());
    assert(!voice_control_capture_claim());
    assert(voice_control_enable(true)==ESP_ERR_INVALID_STATE);
    voice_control_capture_release();
    assert(voice_control_enable(true)==ESP_OK);
    assert(!voice_control_capture_claim());
    voice_control_enable(false);finish_stop(generation);assert(retire_if_idle());
    create_ok = false;
    assert(voice_control_enable(true) == ESP_ERR_NO_MEM);
    assert(!status.enabled && status.state == VOICE_ERROR && !worker);
    create_ok = true;
    assert(voice_control_enable(true) == ESP_OK && worker && status.enabled);
    assert(!retire_if_idle()); /* An on request racing idle teardown is retained. */
    lock = 0;
    assert(voice_control_enable(true) == ESP_ERR_INVALID_STATE);
    assert(!held);
    puts("PASS lifecycle: default off, allowlist, full queue, off/on generation, stale results, retry");
}
'''


def actions_source():
    source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
static bool sd_ready = true, codec_ready = true;
static int counts[] = {3};
#define KIND_AUDIO 0
static char audio_detail[64];
static int audio_state, audio_index, audio_visible, audio_page_request;
static void *audio;
static bool open_ok = true;
static int opens;
static void set_audio_state(int state) { audio_state = state; }
static bool open_audio_index(int index, bool flush) { assert(flush); ++opens; audio_index=index; audio = open_ok ? (void *)1 : NULL; return open_ok; }
'''
    source += '\n' + function('components/media/src/media.c', 'take_audio_cmd')
    return source + r'''
int main(void) {
    take_audio_cmd(5); assert(audio_state == 0 && !audio && opens == 0);
    take_audio_cmd(4); assert(audio_state == 1 && audio && opens == 1 && audio_page_request);
    take_audio_cmd(4); assert(audio_state == 1 && opens == 1);
    take_audio_cmd(5); assert(audio_state == 2 && opens == 1 && !audio_page_request);
    take_audio_cmd(5); assert(audio_state == 2 && opens == 1 && !audio_page_request);
    take_audio_cmd(4); assert(audio_state == 1 && opens == 1);
    take_audio_cmd(2); assert(audio_index == 1 && audio_state == 1);
    take_audio_cmd(3); assert(audio_index == 0 && audio_state == 1);
    take_audio_cmd(5); take_audio_cmd(3); assert(audio_index == 2 && audio_state == 0);
    take_audio_cmd(5); assert(audio_state == 0);
    take_audio_cmd(4); assert(audio_state == 1);
    take_audio_cmd(1); assert(audio_state == 2); /* physical key toggle unchanged */
    take_audio_cmd(1); assert(audio_state == 1);
    sd_ready = false; take_audio_cmd(5); assert(audio_state == 1);
    sd_ready = true; codec_ready = false; take_audio_cmd(5); assert(audio_state == 1);
    codec_ready = true; counts[0] = 0; take_audio_cmd(5); assert(audio_state == 1);
    counts[0] = 3; audio = NULL; audio_state = 0; open_ok = false;
    take_audio_cmd(4); assert(audio_state == 0 && !audio);
    puts("PASS actual media handler: play/pause idempotence, next/previous, no-card/codec/music, decode failure");
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='box3-voice-tests-') as directory:
        work = Path(directory)
        src = ROOT / 'components/voice_control/src'
        queue = ROOT / 'components/media/src/media_command_queue.c'
        run(work, 'core', [ROOT / 'tests/test_voice_core.c', src / 'voice_pcm.c',
                           src / 'voice_policy.c', src / 'voice_model.c', queue],
            ['components/voice_control/src', 'components/media/src'])
        run(work, 'queue', [ROOT / 'tests/test_media_command_queue.c', queue], ['components/media/src'])
        print('PASS existing nine FIFO contracts', flush=True)
        for name, source in [('lifecycle', lifecycle_source()), ('actions', actions_source())]:
            file = work / (name + '.c')
            file.write_text(source)
            run(work, name, [file])


if __name__ == '__main__':
    main()
