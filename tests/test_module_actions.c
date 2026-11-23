#include <assert.h>
#include <stdio.h>

#include "media_command_queue.h"

int main(void)
{
    media_command_queue_t queue;
    media_command_queue_init(&queue);
    for (int kind = MEDIA_COMMAND_AUDIO_TOGGLE; kind <= MEDIA_COMMAND_AUDIO_PAUSE; ++kind) {
        const media_command_t cmd = {.kind = (media_command_kind_t)kind, .view_epoch = 2};
        assert(media_command_queue_submit(&queue, cmd, false, true) == MEDIA_COMMAND_BLOCKED);
    }
    assert(queue.count == 0 && queue.dropped == 0);
    const media_command_t view = {.kind = MEDIA_COMMAND_VIEW_PLAY, .view_epoch = 2};
    assert(media_command_queue_submit(&queue, view, false, false) == MEDIA_COMMAND_BLOCKED);
    assert(media_command_queue_submit(&queue, view, false, true) == MEDIA_COMMAND_QUEUED);

    const media_command_t audio = {.kind = MEDIA_COMMAND_AUDIO_PLAY, .view_epoch = 2};
    for (size_t i = 1; i < MEDIA_COMMAND_QUEUE_CAPACITY; ++i)
        assert(media_command_queue_submit(&queue, audio, true, false) == MEDIA_COMMAND_QUEUED);
    assert(media_command_queue_submit(&queue, audio, true, false) == MEDIA_COMMAND_FULL);
    assert(queue.count == MEDIA_COMMAND_QUEUE_CAPACITY && queue.dropped == 1);
    puts("PASS Modules: media command admission");
}
