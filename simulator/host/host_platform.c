/* Implementations of the small ESP-IDF / FreeRTOS surface the firmware UI uses:
   esp_err_t names, heap_caps_*, esp_timer (one thread per timer) and FreeRTOS
   tasks (one Windows thread each). */
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "host_sim.h"
#include "host_os.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *esp_err_to_name(esp_err_t err)
{
    switch (err) {
    case ESP_OK: return "ESP_OK";
    case ESP_FAIL: return "ESP_FAIL";
    case ESP_ERR_NO_MEM: return "ESP_ERR_NO_MEM";
    case ESP_ERR_INVALID_ARG: return "ESP_ERR_INVALID_ARG";
    case ESP_ERR_INVALID_STATE: return "ESP_ERR_INVALID_STATE";
    case ESP_ERR_INVALID_SIZE: return "ESP_ERR_INVALID_SIZE";
    case ESP_ERR_NOT_FOUND: return "ESP_ERR_NOT_FOUND";
    case ESP_ERR_NOT_SUPPORTED: return "ESP_ERR_NOT_SUPPORTED";
    case ESP_ERR_TIMEOUT: return "ESP_ERR_TIMEOUT";
    case ESP_ERR_INVALID_RESPONSE: return "ESP_ERR_INVALID_RESPONSE";
    default: return "ESP_ERR_UNKNOWN";
    }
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

void heap_caps_free(void *ptr) { free(ptr); }

size_t heap_caps_get_free_size(uint32_t caps)
{
    (void)caps;
    return 4u * 1024u * 1024u;
}

size_t heap_caps_get_largest_free_block(uint32_t caps)
{
    (void)caps;
    return 2u * 1024u * 1024u;
}

/* ---------------- esp_timer ---------------- */

struct esp_timer {
    esp_timer_cb_t callback;
    void *arg;
    char name[32];
    HANDLE thread;
    volatile LONG running;
    uint64_t period_us;
};

int64_t esp_timer_get_time(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (int64_t)((double)now.QuadPart * 1000000.0 / (double)freq.QuadPart);
}

static void tick_rate_note(uint64_t period_us);

static DWORD WINAPI timer_proc(LPVOID param)
{
    struct esp_timer *timer = (struct esp_timer *)param;
    uint64_t next = (uint64_t)esp_timer_get_time();
    while (InterlockedCompareExchange(&timer->running, 1, 1) == 1) {
        next += timer->period_us;
        const int64_t now = esp_timer_get_time();
        if ((int64_t)next > now) {
            const DWORD ms = (DWORD)(((int64_t)next - now) / 1000);
            if (ms > 0) Sleep(ms);
        } else {
            /* Fell behind (host scheduling): run now and re-base, never spin. */
            next = (uint64_t)now;
        }
        if (InterlockedCompareExchange(&timer->running, 1, 1) != 1) break;
        if (timer->callback) timer->callback(timer->arg);
        tick_rate_note(timer->period_us);
    }
    return 0;
}

/* How often the 2 ms timer actually fires. Windows' Sleep is not a 2 ms timer even
   with timeBeginPeriod(1) (this host manages ~130-500 callbacks/s, i.e. LVGL's own
   time base can run several times slower than real time), which is exactly why the
   simulator sources lv_tick_get() from the host clock instead of from lv_tick_inc():
   see the lv_tick_set_cb() call in host_board.c. Reported by --fps-probe. */
static volatile LONG s_tick_calls;
static volatile LONG s_tick_rate;
static DWORD s_tick_last;

static void tick_rate_note(uint64_t period_us)
{
    if (period_us != 2000) return;
    InterlockedIncrement(&s_tick_calls);
    const DWORD now = GetTickCount();
    if (s_tick_last == 0) s_tick_last = now;
    if (now - s_tick_last >= 1000) {
        InterlockedExchange(&s_tick_rate, InterlockedExchange(&s_tick_calls, 0));
        s_tick_last = now;
    }
}

int host_platform_tick_rate(void) { return (int)InterlockedCompareExchange(&s_tick_rate, 0, 0); }

esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out)
{
    if (!args || !out) return ESP_ERR_INVALID_ARG;
    struct esp_timer *timer = calloc(1, sizeof(*timer));
    if (!timer) return ESP_ERR_NO_MEM;
    timer->callback = args->callback;
    timer->arg = args->arg;
    snprintf(timer->name, sizeof(timer->name), "%s", args->name ? args->name : "timer");
    *out = timer;
    return ESP_OK;
}

esp_err_t esp_timer_start_periodic(esp_timer_handle_t timer, uint64_t period_us)
{
    if (!timer || period_us == 0) return ESP_ERR_INVALID_ARG;
    timer->period_us = period_us;
    InterlockedExchange(&timer->running, 1);
    timer->thread = CreateThread(NULL, 0, timer_proc, timer, 0, NULL);
    return timer->thread ? ESP_OK : ESP_FAIL;
}

esp_err_t esp_timer_stop(esp_timer_handle_t timer)
{
    if (!timer) return ESP_ERR_INVALID_ARG;
    InterlockedExchange(&timer->running, 0);
    if (timer->thread) {
        WaitForSingleObject(timer->thread, 1000);
        CloseHandle(timer->thread);
        timer->thread = NULL;
    }
    return ESP_OK;
}

/* ---------------- FreeRTOS tasks ---------------- */

typedef struct {
    TaskFunction_t fn;
    void *arg;
} task_start_t;

static DWORD WINAPI task_proc(LPVOID param)
{
    task_start_t start = *(task_start_t *)param;
    free(param);
    start.fn(start.arg);
    return 0;
}

BaseType_t xTaskCreate(TaskFunction_t task, const char *name, uint32_t stack_depth, void *arg,
                       UBaseType_t priority, void *created_handle)
{
    (void)name;
    (void)priority;
    (void)created_handle;
    task_start_t *start = malloc(sizeof(*start));
    if (!start) return pdFAIL;
    start->fn = task;
    start->arg = arg;
    /* The firmware's stack budgets are tuned for xtensa, whose frames and
       interrupt usage the host does not share; a host stack of the same size
       overflows and trips the CRT's stack-cookie fail-fast. Give every thread a
       comfortable floor and keep the firmware's number as a lower bound, so the
       simulator never pretends to validate the board's stack sizing either way. */
    const uint32_t host_stack = stack_depth < 262144u ? 262144u : stack_depth;
    HANDLE thread = CreateThread(NULL, host_stack, task_proc, start, 0, NULL);
    if (!thread) {
        free(start);
        return pdFAIL;
    }
    CloseHandle(thread);
    return pdPASS;
}

/* How often the firmware's tasks sleep. One full sleep separates two lv_timer_handler()
   calls in ui_shell.c's loop, so with LVGL's time base on the host clock this is also
   the ceiling on how often the display can refresh. Reported by --fps-probe. */
static volatile LONG s_delay_calls;
static volatile LONG s_delay_rate;
static DWORD s_delay_last;

void vTaskDelay(TickType_t ticks)
{
    DWORD ms = (DWORD)(ticks * (1000u / configTICK_RATE_HZ));
    if (ms == 0) ms = 1;

    InterlockedIncrement(&s_delay_calls);
    const DWORD now = GetTickCount();
    if (s_delay_last == 0) s_delay_last = now;
    if (now - s_delay_last >= 1000) {
        InterlockedExchange(&s_delay_rate, InterlockedExchange(&s_delay_calls, 0));
        s_delay_last = now;
    }

    Sleep(ms);
}

int host_platform_loop_rate(void) { return (int)InterlockedCompareExchange(&s_delay_rate, 0, 0); }

void vTaskDelete(void *handle) { (void)handle; }

TickType_t xTaskGetTickCount(void) { return (TickType_t)(GetTickCount64() / (1000u / configTICK_RATE_HZ)); }
