/* Three media_audio_next() calls before the worker consumes one must leave
   media_audio_info().index == 3 on a five-track card. The worker's first
   esp_timer_get_time() waits on a Win32 release event (a clock gate on the
   system timer, not a hook into media private state). media_start reads the
   clock on the main thread and is not held. Optional argv[2]: mixed, full,
   gallery, peek. */

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "media.h"
#include "sim_vfs.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"

#define WORKER_ENTER_TIMEOUT_MS 5000u
#define SETTLE_TIMEOUT_MS 3000u
#define POLL_SLEEP_MS 20u

static DWORD s_main_tid;
static HANDLE s_worker_entered;
static HANDLE s_release;
static volatile LONG s_worker_clock_held;
static volatile LONG s_skew_first_worker_clock;

/* Main calls this from media_start before CreateThread, so the frequency
   store is done before the worker can enter. */
static int64_t qpc_us(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    int64_t ticks;
    int64_t hz;

    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    ticks = (int64_t)now.QuadPart;
    hz = (int64_t)freq.QuadPart;
    return (ticks / hz) * 1000000 + (ticks % hz) * 1000000 / hz;
}

int64_t esp_timer_get_time(void)
{
    int held_gate = 0;

    if (GetCurrentThreadId() != s_main_tid &&
        InterlockedCompareExchange(&s_worker_clock_held, 1, 0) == 0) {
        /* Manual-reset: the test may signal release before this wait starts. */
        SetEvent(s_worker_entered);
        WaitForSingleObject(s_release, INFINITE);
        held_gate = 1;
    }
    /* Nocard: this gated read is 3s behind, so the next read trips the 2s rescan before dispatch. */
    if (held_gate && InterlockedCompareExchange(&s_skew_first_worker_clock, 0, 1) == 1) {
        return qpc_us() - 3000000;
    }
    return qpc_us();
}

void *heap_caps_malloc(size_t size, uint32_t caps)
{
    (void)caps;
    return malloc(size);
}

void *heap_caps_calloc(size_t count, size_t size, uint32_t caps)
{
    (void)caps;
    return calloc(count, size);
}

void *heap_caps_realloc(void *ptr, size_t size, uint32_t caps)
{
    (void)caps;
    return realloc(ptr, size);
}

void heap_caps_free(void *ptr)
{
    free(ptr);
}

size_t heap_caps_get_free_size(uint32_t caps)
{
    (void)caps;
    return (size_t)64 * 1024 * 1024;
}

bool media_should_yield(void);

static int wait_audio(media_audio_info_t *info, int index, int count, int state, int match_state)
{
    DWORD start = GetTickCount();

    memset(info, 0, sizeof(*info));
    for (;;) {
        media_audio_info(info);
        if (info->count == count && info->index == index &&
            (!match_state || info->state == state)) {
            return 1;
        }
        if (GetTickCount() - start >= SETTLE_TIMEOUT_MS) return 0;
        Sleep(POLL_SLEEP_MS);
    }
}

int main(int argc, char **argv)
{
    DWORD start;
    int step;
    int nocard;
    media_audio_info_t info;

    if (argc < 2 || argv[1] == NULL || argv[1][0] == 0) {
        fprintf(stderr, "usage: test_media_commands <card-root>\n");
        return 1;
    }

    s_main_tid = GetCurrentThreadId();
    s_worker_entered = CreateEventA(NULL, TRUE, FALSE, NULL);
    s_release = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (s_worker_entered == NULL || s_release == NULL) {
        fprintf(stderr, "HARNESS_FAIL CreateEvent\n");
        return 1;
    }

    nocard = argc >= 3 && argv[2] != NULL && argv[2][0] != 0 && strcmp(argv[2], "nocard") == 0;
    if (nocard && (argc < 4 || argv[3] == NULL || argv[3][0] == 0)) {
        fprintf(stderr, "usage: test_media_commands <dest-card> nocard <fixture-card>\n");
        return 1;
    }

    sim_vfs_init(argv[1]);
    if (nocard) {
        if (sim_vfs_card_present()) {
            fprintf(stderr, "HARNESS_FAIL destination already exists: %s\n", argv[1]);
            return 1;
        }
    } else if (!sim_vfs_card_present()) {
        fprintf(stderr, "HARNESS_FAIL card root not found: %s\n", argv[1]);
        return 1;
    }

    media_start(NULL, NULL, true);

    if (WaitForSingleObject(s_worker_entered, WORKER_ENTER_TIMEOUT_MS) != WAIT_OBJECT_0) {
        fprintf(stderr, "HARNESS_FAIL worker clock gate not entered within %u ms\n",
                WORKER_ENTER_TIMEOUT_MS);
        return 1;
    }

    if (argc >= 3 && argv[2] != NULL && argv[2][0] != 0 && strcmp(argv[2], "mixed") == 0) {
        media_audio_next();
        media_audio_toggle();
        media_audio_prev();
        SetEvent(s_release);
        if (!wait_audio(&info, 0, 5, 1, 1)) {
            printf("REGRESSION_FAIL mixed index observed=%d expected=0 state observed=%d expected=1 count=%d detail=[%s]\n",
                   info.index, info.state, info.count, info.detail);
            fflush(stdout);
            return 1;
        }
        printf("PASS mixed index=%d state=%d count=%d\n", info.index, info.state, info.count);
        fflush(stdout);
        return 0;
    }

    if (argc >= 3 && argv[2] != NULL && argv[2][0] != 0 && strcmp(argv[2], "full") == 0) {
        for (step = 0; step < 38; step++) media_audio_next();
        SetEvent(s_release);
        start = GetTickCount();
        memset(&info, 0, sizeof(info));
        for (;;) {
            media_audio_info(&info);
            if (info.index != 0) break;
            if (GetTickCount() - start >= SETTLE_TIMEOUT_MS) break;
            Sleep(POLL_SLEEP_MS);
        }
        if (info.index == 0) {
            printf("REGRESSION_FAIL full index stayed 0 before barrier count=%d detail=[%s]\n",
                   info.count, info.detail);
            fflush(stdout);
            return 1;
        }
        /* One slot has freed. Toggle is the accepted tail; this case has no other producer. */
        media_audio_toggle();
        start = GetTickCount();
        for (;;) {
            media_audio_info(&info);
            if (info.state == 1) break;
            if (GetTickCount() - start >= SETTLE_TIMEOUT_MS) break;
            Sleep(POLL_SLEEP_MS);
        }
        if (info.state == 1 && info.index == 2 && info.count == 5) {
            printf("PASS full index=%d count=%d\n", info.index, info.count);
            fflush(stdout);
            return 0;
        }
        printf("REGRESSION_FAIL full index observed=%d expected=2 state observed=%d expected=1 count observed=%d expected=5 detail=[%s]\n",
               info.index, info.state, info.count, info.detail);
        fflush(stdout);
        return 1;
    }

    if (argc >= 3 && argv[2] != NULL && argv[2][0] != 0 && strcmp(argv[2], "gallery") == 0) {
        media_view_info_t view;
        DWORD t0;
        media_view_request(120, 80);
        media_view_step(1);
        media_audio_next();
        media_view_halt();
        media_view_request(120, 80);
        media_view_step(1);
        SetEvent(s_release);
        t0 = GetTickCount();
        memset(&info, 0, sizeof(info));
        memset(&view, 0, sizeof(view));
        for (;;) {
            media_audio_info(&info);
            media_view_info(&view);
            if (info.count == 5 && info.index == 1 && view.count == 3 && view.index == 1) break;
            if (GetTickCount() - t0 >= SETTLE_TIMEOUT_MS) break;
            Sleep(POLL_SLEEP_MS);
        }
        if (info.count == 5 && info.index == 1 && view.count == 3 && view.index == 1) {
            printf("PASS gallery audio=%d view=%d\n", info.index, view.index);
            fflush(stdout);
            return 0;
        }
        printf("REGRESSION_FAIL gallery audio observed=%d expected=1 view observed=%d expected=1 audio_count=%d view_count=%d detail=[%s]\n",
               info.index, view.index, info.count, view.count, info.detail);
        fflush(stdout);
        return 1;
    }

    if (argc >= 3 && argv[2] != NULL && argv[2][0] != 0 && strcmp(argv[2], "peek") == 0) {
        media_view_info_t view;
        int pending;
        media_view_request(120, 80);
        media_view_step(1);
        media_audio_next();
        media_view_halt();
        media_view_request(120, 80);
        pending = media_should_yield() ? 1 : 0;
        media_audio_info(&info);
        media_view_info(&view);
        if (!pending || info.index != 0 || info.count != 5 || view.index != 0 || view.count != 3) {
            printf("REGRESSION_FAIL peek before release yield=%d audio=%d view=%d audio_count=%d view_count=%d\n",
                   pending, info.index, view.index, info.count, view.count);
            fflush(stdout);
            return 1;
        }
        SetEvent(s_release);
        if (!wait_audio(&info, 1, 5, 0, 0)) {
            printf("REGRESSION_FAIL peek audio observed=%d expected=1 count=%d detail=[%s]\n",
                   info.index, info.count, info.detail);
            fflush(stdout);
            return 1;
        }
        media_view_info(&view);
        if (view.index != 0 || view.count != 3) {
            printf("REGRESSION_FAIL peek view index=%d count=%d\n", view.index, view.count);
            fflush(stdout);
            return 1;
        }
        printf("PASS peek yield=1 audio=%d view=%d\n", info.index, view.index);
        fflush(stdout);
        return 0;
    }

    if (argc >= 3 && argv[2] != NULL && argv[2][0] != 0 && strcmp(argv[2], "hidden") == 0) {
        media_view_info_t view;
        DWORD t0;
        media_view_request(120, 80);
        media_view_halt();
        media_view_step(1);
        media_audio_next();
        SetEvent(s_release);
        t0 = GetTickCount();
        memset(&info, 0, sizeof(info));
        memset(&view, 0, sizeof(view));
        for (;;) {
            media_audio_info(&info);
            media_view_info(&view);
            if (info.count == 5 && info.index == 1 && view.count == 3 && view.index == 0) break;
            if (GetTickCount() - t0 >= SETTLE_TIMEOUT_MS) break;
            Sleep(POLL_SLEEP_MS);
        }
        if (info.count == 5 && info.index == 1 && view.count == 3 && view.index == 0) {
            printf("PASS hidden audio=%d view=%d\n", info.index, view.index);
            fflush(stdout);
            return 0;
        }
        printf("REGRESSION_FAIL hidden audio observed=%d expected=1 view observed=%d expected=0 audio_count=%d view_count=%d detail=[%s]\n",
               info.index, view.index, info.count, view.count, info.detail);
        fflush(stdout);
        return 1;
    }

    if (nocard) {
        if (media_sd_ready()) {
            printf("REGRESSION_FAIL nocard media_sd_ready at clock gate\n");
            fflush(stdout);
            return 1;
        }
        media_audio_next();
        media_audio_next();
        media_audio_next();
        InterlockedExchange(&s_skew_first_worker_clock, 1);
        if (!MoveFileA(argv[3], argv[1])) {
            fprintf(stderr, "HARNESS_FAIL MoveFileA %lu\n", (unsigned long)GetLastError());
            return 1;
        }
        SetEvent(s_release);
        start = GetTickCount();
        memset(&info, 0, sizeof(info));
        for (;;) {
            media_audio_info(&info);
            if (info.count == 5 && !media_should_yield()) break;
            if (GetTickCount() - start >= SETTLE_TIMEOUT_MS) break;
            Sleep(POLL_SLEEP_MS);
        }
        if (info.count == 5 && !media_should_yield() && info.index == 0 && info.state == 0) {
            printf("PASS nocard index=%d state=%d count=%d\n", info.index, info.state, info.count);
            fflush(stdout);
            return 0;
        }
        printf("REGRESSION_FAIL nocard index observed=%d expected=0 state observed=%d expected=0 count observed=%d expected=5 yield=%d detail=[%s]\n",
               info.index, info.state, info.count, media_should_yield() ? 1 : 0, info.detail);
        fflush(stdout);
        return 1;
    }

    if (argc >= 3 && argv[2] != NULL && argv[2][0] != 0) {
        fprintf(stderr, "usage: test_media_commands <card-root> [mixed|full|gallery|peek|hidden|nocard]\n");
        return 1;
    }

    for (step = 0; step < 3; step++) media_audio_next();
    SetEvent(s_release);

    /* media_proc is still running at either return. Process exit ends it.
       Freeing its buffers here would race the worker. */
    memset(&info, 0, sizeof(info));
    start = GetTickCount();
    for (;;) {
        media_audio_info(&info);
        if (info.count == 5 && info.index == 3) break;
        if (GetTickCount() - start >= SETTLE_TIMEOUT_MS) break;
        Sleep(POLL_SLEEP_MS);
    }

    if (info.count == 5 && info.index == 3) {
        printf("PASS index=%d count=%d\n", info.index, info.count);
        fflush(stdout);
        return 0;
    }

    printf("REGRESSION_FAIL index observed=%d expected=3 count observed=%d expected=5 detail=[%s]\n",
           info.index, info.count, info.detail);
    fflush(stdout);
    return 1;
}
