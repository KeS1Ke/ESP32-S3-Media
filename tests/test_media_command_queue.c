#include "media_command_queue.h"

#include <assert.h>
#include <stdint.h>

static media_command_t make_cmd(media_command_kind_t kind, int argument, uint32_t view_epoch)
{
    media_command_t command;

    command.kind = kind;
    command.argument = argument;
    command.view_epoch = view_epoch;
    return command;
}

static void assert_pop(media_command_queue_t *queue, media_command_kind_t kind, int argument,
                       uint32_t view_epoch)
{
    media_command_t out;

    assert(media_command_queue_pop(queue, &out));
    assert(out.kind == kind);
    assert(out.argument == argument);
    assert(out.view_epoch == view_epoch);
}

static void test_ordered_three_next(void)
{
    media_command_queue_t queue;

    media_command_queue_init(&queue);
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_NEXT, 1, 7)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_NEXT, 2, 7)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_NEXT, 3, 7)));
    assert(media_command_queue_pending(&queue));
    assert_pop(&queue, MEDIA_COMMAND_AUDIO_NEXT, 1, 7);
    assert_pop(&queue, MEDIA_COMMAND_AUDIO_NEXT, 2, 7);
    assert_pop(&queue, MEDIA_COMMAND_AUDIO_NEXT, 3, 7);
    assert(!media_command_queue_pending(&queue));
}

static void test_mixed_commands(void)
{
    media_command_queue_t queue;
    media_command_t out;

    media_command_queue_init(&queue);
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_TOGGLE, 10, 1)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_NEXT, 11, 2)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_PREV, 12, 3)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PAGE_PREV, 13, 4)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PLAY, 14, 5)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_CYCLE, 15, 6)));
    assert_pop(&queue, MEDIA_COMMAND_AUDIO_TOGGLE, 10, 1);
    assert_pop(&queue, MEDIA_COMMAND_VIEW_NEXT, 11, 2);
    assert_pop(&queue, MEDIA_COMMAND_AUDIO_PREV, 12, 3);
    assert_pop(&queue, MEDIA_COMMAND_VIEW_PAGE_PREV, 13, 4);
    assert_pop(&queue, MEDIA_COMMAND_VIEW_PLAY, 14, 5);
    assert_pop(&queue, MEDIA_COMMAND_VIEW_CYCLE, 15, 6);
    assert(!media_command_queue_pop(&queue, &out));
}

static void test_full_rejects_new_command(void)
{
    media_command_queue_t queue;
    size_t head;
    size_t tail;
    size_t count;
    int i;

    media_command_queue_init(&queue);
    for (i = 0; i < (int)MEDIA_COMMAND_QUEUE_CAPACITY; i++) {
        assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_NEXT, i, 1)));
    }
    assert(queue.count == MEDIA_COMMAND_QUEUE_CAPACITY);
    assert(queue.dropped == 0);

    head = queue.head;
    tail = queue.tail;
    count = queue.count;
    assert(!media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_TOGGLE, 999, 42)));
    assert(!media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_PREV, 1000, 42)));
    assert(queue.dropped == 2);
    assert(queue.head == head);
    assert(queue.tail == tail);
    assert(queue.count == count);

    for (i = 0; i < (int)MEDIA_COMMAND_QUEUE_CAPACITY; i++) {
        assert_pop(&queue, MEDIA_COMMAND_VIEW_NEXT, i, 1);
    }
    assert(!media_command_queue_pending(&queue));
}

static void test_wrap_around(void)
{
    media_command_queue_t queue;
    size_t head;
    size_t tail;
    size_t count;
    int i;

    media_command_queue_init(&queue);
    for (i = 0; i < (int)MEDIA_COMMAND_QUEUE_CAPACITY; i++) {
        assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_NEXT, i, 8)));
    }
    for (i = 0; i < 20; i++) {
        assert_pop(&queue, MEDIA_COMMAND_AUDIO_NEXT, i, 8);
    }
    for (i = 0; i < 20; i++) {
        assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PREV, 100 + i, 9)));
    }
    assert(queue.count == MEDIA_COMMAND_QUEUE_CAPACITY);
    assert(queue.head == 20);
    assert(queue.tail == 20);

    head = queue.head;
    tail = queue.tail;
    count = queue.count;
    assert(!media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_CYCLE, 77, 9)));
    assert(queue.dropped == 1);
    assert(queue.head == head);
    assert(queue.tail == tail);
    assert(queue.count == count);

    for (i = 20; i < (int)MEDIA_COMMAND_QUEUE_CAPACITY; i++) {
        assert_pop(&queue, MEDIA_COMMAND_AUDIO_NEXT, i, 8);
    }
    for (i = 0; i < 20; i++) {
        assert_pop(&queue, MEDIA_COMMAND_VIEW_PREV, 100 + i, 9);
    }
    assert(!media_command_queue_pending(&queue));
}

static void test_peek_does_not_consume(void)
{
    media_command_queue_t queue;
    media_command_t out;

    media_command_queue_init(&queue);
    assert(!media_command_queue_peek(&queue, &out));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PAGE_NEXT, 1, 3)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PAGE_PREV, 2, 3)));

    assert(media_command_queue_peek(&queue, &out));
    assert(out.kind == MEDIA_COMMAND_VIEW_PAGE_NEXT);
    assert(out.argument == 1);
    assert(out.view_epoch == 3);
    assert(queue.count == 2);
    assert(media_command_queue_peek(&queue, &out));
    assert(out.argument == 1);
    assert(queue.count == 2);

    assert_pop(&queue, MEDIA_COMMAND_VIEW_PAGE_NEXT, 1, 3);
    assert(media_command_queue_peek(&queue, &out));
    assert(out.kind == MEDIA_COMMAND_VIEW_PAGE_PREV);
    assert(out.argument == 2);
    assert(queue.count == 1);
    assert_pop(&queue, MEDIA_COMMAND_VIEW_PAGE_PREV, 2, 3);
    assert(!media_command_queue_peek(&queue, &out));
    assert(!media_command_queue_pending(&queue));
}

static void test_discard_stale_view_keeps_audio_and_current(void)
{
    media_command_queue_t queue;

    media_command_queue_init(&queue);
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_TOGGLE, 1, 99)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_NEXT, 2, 5)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PREV, 3, 4)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_DELETE, 10, 4)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_PREV, 4, 4)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PAGE_NEXT, 5, 5)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PAGE_PREV, 6, 0)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PLAY, 7, 5)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_CYCLE, 8, 6)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_NEXT, 9, 5)));

    media_command_queue_discard_stale_view(&queue, 5);
    assert(queue.count == 7);
    assert_pop(&queue, MEDIA_COMMAND_AUDIO_TOGGLE, 1, 99);
    assert_pop(&queue, MEDIA_COMMAND_VIEW_NEXT, 2, 5);
    assert_pop(&queue, MEDIA_COMMAND_VIEW_DELETE, 10, 4);
    assert_pop(&queue, MEDIA_COMMAND_AUDIO_PREV, 4, 4);
    assert_pop(&queue, MEDIA_COMMAND_VIEW_PAGE_NEXT, 5, 5);
    assert_pop(&queue, MEDIA_COMMAND_VIEW_PLAY, 7, 5);
    assert_pop(&queue, MEDIA_COMMAND_AUDIO_NEXT, 9, 5);
    assert(!media_command_queue_pending(&queue));
}

static void test_discard_preserves_order_across_wrap(void)
{
    media_command_queue_t queue;
    media_command_t ignored;
    int i;

    media_command_queue_init(&queue);
    for (i = 0; i < (int)MEDIA_COMMAND_QUEUE_CAPACITY; i++) {
        assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_NEXT, i, 1)));
    }
    for (i = 0; i < 4; i++) {
        assert(media_command_queue_pop(&queue, &ignored));
    }
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_NEXT, 50, 2)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_PREV, 51, 9)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PREV, 52, 3)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PLAY, 53, 2)));

    media_command_queue_discard_stale_view(&queue, 2);
    for (i = 4; i < (int)MEDIA_COMMAND_QUEUE_CAPACITY; i++) {
        assert_pop(&queue, MEDIA_COMMAND_AUDIO_NEXT, i, 1);
    }
    assert_pop(&queue, MEDIA_COMMAND_VIEW_NEXT, 50, 2);
    assert_pop(&queue, MEDIA_COMMAND_AUDIO_PREV, 51, 9);
    assert_pop(&queue, MEDIA_COMMAND_VIEW_PLAY, 53, 2);
    assert(!media_command_queue_pending(&queue));
}

static void test_epoch_wrap_uses_equality(void)
{
    media_command_queue_t queue;
    const uint32_t wrapped = UINT32_MAX;

    media_command_queue_init(&queue);
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_TOGGLE, 1, 0)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_NEXT, 2, 0)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PREV, 3, wrapped)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PLAY, 4, 1)));
    media_command_queue_discard_stale_view(&queue, 0);
    assert(queue.count == 2);
    assert_pop(&queue, MEDIA_COMMAND_AUDIO_TOGGLE, 1, 0);
    assert_pop(&queue, MEDIA_COMMAND_VIEW_NEXT, 2, 0);

    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_NEXT, 5, 0)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_CYCLE, 6, wrapped)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_NEXT, 7, 0)));
    media_command_queue_discard_stale_view(&queue, wrapped);
    assert(queue.count == 2);
    assert_pop(&queue, MEDIA_COMMAND_AUDIO_NEXT, 5, 0);
    assert_pop(&queue, MEDIA_COMMAND_VIEW_CYCLE, 6, wrapped);
    assert(!media_command_queue_pending(&queue));
}

static void test_clear_and_init(void)
{
    media_command_queue_t queue;
    media_command_t out;
    int i;

    media_command_queue_init(&queue);
    assert(!media_command_queue_pending(&queue));
    assert(queue.dropped == 0);
    assert(queue.head == 0);
    assert(queue.tail == 0);
    assert(queue.count == 0);

    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_CYCLE, 1, 4)));
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_TOGGLE, 2, 4)));
    media_command_queue_clear(&queue);
    assert(!media_command_queue_pending(&queue));
    assert(!media_command_queue_pop(&queue, &out));
    assert(!media_command_queue_peek(&queue, &out));
    assert(queue.count == 0);
    assert(queue.head == 0);
    assert(queue.tail == 0);
    assert(queue.dropped == 0);

    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_NEXT, 3, 1)));
    for (i = 0; i < (int)MEDIA_COMMAND_QUEUE_CAPACITY - 1; i++) {
        assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_NEXT, i, 1)));
    }
    assert(!media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_VIEW_PREV, 8, 1)));
    assert(queue.dropped == 1);
    media_command_queue_clear(&queue);
    assert(!media_command_queue_pending(&queue));
    assert(queue.count == 0);
    assert(queue.dropped == 1);
    assert(media_command_queue_push(&queue, make_cmd(MEDIA_COMMAND_AUDIO_PREV, 9, 2)));
    assert(media_command_queue_pending(&queue));

    media_command_queue_init(&queue);
    assert(queue.dropped == 0);
    assert(queue.count == 0);
    assert(queue.head == 0);
    assert(queue.tail == 0);
    assert(!media_command_queue_pending(&queue));
    assert(!media_command_queue_pop(&queue, &out));
}

int main(void)
{
    test_ordered_three_next();
    test_mixed_commands();
    test_full_rejects_new_command();
    test_wrap_around();
    test_peek_does_not_consume();
    test_discard_stale_view_keeps_audio_and_current();
    test_discard_preserves_order_across_wrap();
    test_epoch_wrap_uses_equality();
    test_clear_and_init();
    return 0;
}
