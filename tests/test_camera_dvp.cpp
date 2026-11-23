#include <cassert>
#include <cstdio>
#include <cstdlib>

#include "camera.h"
#include "esp_camera.h"
#include "esp_heap_caps.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

struct HostMutex { bool given; };
static HostMutex complete;
static TickType_t now;
static void (*worker)(void *);
static void (*delay_hook)(TickType_t ticks);
static int allocations, live, deinit_calls, returned, frame_calls, completion_waits;
static int fail_allocation, fail_frames;
static esp_err_t init_result = ESP_OK;
static bool create_ok = true;
static bool test_recovery;
static camera_frame_t held;
alignas(16) static uint8_t pixels[CAMERA_FRAME_W * CAMERA_FRAME_H * 2];
static camera_fb_t frame{pixels, sizeof(pixels), CAMERA_FRAME_W, CAMERA_FRAME_H, PIXFORMAT_RGB565};

void portENTER_CRITICAL(portMUX_TYPE *mux) { assert(mux->depth++ == 0); }
void portEXIT_CRITICAL(portMUX_TYPE *mux) { assert(--mux->depth == 0); }
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return &complete; }
int xSemaphoreTake(SemaphoreHandle_t sem, TickType_t ticks)
{
    assert(sem == &complete && ticks == 5000);
    ++completion_waits;
    if (!sem->given) return 0;
    sem->given = false;
    return pdTRUE;
}

int xSemaphoreGive(SemaphoreHandle_t sem)
{
    assert(sem == &complete && !sem->given);
    sem->given = true;
    return pdPASS;
}

int xTaskCreatePinnedToCore(void (*task)(void *), const char *, unsigned,
                            void *, unsigned, TaskHandle_t *, int core)
{
    assert(core == 1 && worker == nullptr);
    if (!create_ok) return 0;
    worker = task;
    return pdPASS;
}

void vTaskDelete(TaskHandle_t handle) { assert(handle == nullptr); worker = nullptr; }
TickType_t xTaskGetTickCount(void) { return now; }
void vTaskDelay(TickType_t ticks)
{
    now += ticks;
    if (delay_hook) delay_hook(ticks);
}

void *heap_caps_malloc(size_t bytes, unsigned caps)
{
    assert(bytes == sizeof(pixels) && caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (++allocations == fail_allocation) return nullptr;
    void *p = std::malloc(bytes);
    assert(p);
    ++live;
    return p;
}

void heap_caps_free(void *buffer)
{
    if (buffer) --live;
    std::free(buffer);
}

esp_err_t esp_camera_init(const camera_config_t *config)
{
    assert(config->pixel_format == PIXFORMAT_RGB565 && config->fb_location == CAMERA_FB_IN_PSRAM);
    return init_result;
}

esp_err_t esp_camera_deinit(void) { ++deinit_calls; return ESP_OK; }

sensor_t *esp_camera_sensor_get(void)
{
    static sensor_t sensor{
        [](sensor_t *, int format) { assert(format == PIXFORMAT_RGB565); return 0; },
        [](sensor_t *, int addr, int mask) { assert(addr == 0x24 && mask == 0x0f); return 6; },
        {0x9b}, 0x21,
    };
    return &sensor;
}

camera_fb_t *esp_camera_fb_get(void)
{
    if (fail_frames > 0) {
        --fail_frames;
        return nullptr;
    }
    if (test_recovery) {
        if (++frame_calls == 1) {
            assert(camera_state() == CAMERA_STATE_ERROR);
            return &frame;
        }
        assert(camera_state() == CAMERA_STATE_STREAMING && returned == 1);
        camera_still_t still{};
        assert(camera_capture_still(&still, 0) == ESP_OK);
        assert(still.data[0] == 0x34 && still.data[1] == 0x12);
        camera_still_free(&still);
        camera_close();
        return &frame;
    }
    if (++frame_calls == 1) return &frame;
    assert(camera_state() == CAMERA_STATE_STREAMING && returned == 1);
    camera_still_t still{};
    fail_allocation = allocations + 1;
    assert(camera_capture_still(&still, 0) == ESP_ERR_NO_MEM && !still.data);
    assert(camera_capture_still(&still, 0) == ESP_OK && still.len == sizeof(pixels));
    assert(still.data[0] == 0x34 && still.data[1] == 0x12 && still.data[2] == 0xcd && still.data[3] == 0xab);
    camera_still_free(&still);
    assert(!camera_grab(nullptr, 0));
    assert(camera_grab(&held, 0) && held.pixels[0] == 0x1234 && held.pixels[1] == 0xabcd);

    camera_close();
    assert(camera_state() == CAMERA_STATE_ERROR && live == 2 && completion_waits == 1);
    const TickType_t t0 = now;
    assert(camera_capture_still(&still, 500) == ESP_ERR_INVALID_STATE && now == t0);
    return &frame;
}

void esp_camera_fb_return(camera_fb_t *out) { assert(out == &frame); ++returned; }

int main()
{
    camera_still_t still{};
    assert(camera_capture_still(&still, 500) == ESP_ERR_INVALID_STATE && now == 0);

    fail_allocation = 2;
    assert(camera_open() == ESP_ERR_NO_MEM && !live);
    assert(camera_capture_still(&still, 500) == ESP_ERR_INVALID_STATE && now == 0);
    camera_close();
    assert(camera_state() == CAMERA_STATE_CLOSED);
    create_ok = false;
    assert(camera_open() == ESP_ERR_NO_MEM && !live);
    camera_close();
    create_ok = true;
    fail_allocation = 0;

    pixels[0] = 0x12;
    pixels[1] = 0x34;
    pixels[2] = 0xab;
    pixels[3] = 0xcd;
    assert(camera_open() == ESP_OK && live == 2);
    worker(nullptr);
    assert(!worker && complete.given && returned == 2 && deinit_calls == 1);
    camera_release(nullptr);
    camera_frame_t wrong = held;
    ++wrong.seq;
    camera_release(&wrong);
    camera_close();
    assert(camera_state() == CAMERA_STATE_ERROR && live == 2 && completion_waits == 2);
    camera_release(&held);
    camera_close();
    assert(camera_state() == CAMERA_STATE_CLOSED && !live && completion_waits == 2);
    camera_close();
    assert(!live && completion_waits == 2);

    /* Recoverable frame_failed() error wait keeps polling while worker runs. */
    frame_calls = 0;
    returned = 0;
    fail_frames = 10;
    test_recovery = true;
    delay_hook = [](TickType_t ticks) {
        if (ticks != 100) return;
        delay_hook = nullptr;
        assert(camera_state() == CAMERA_STATE_ERROR);
        camera_still_t s{};
        const TickType_t t0 = now;
        assert(camera_capture_still(&s, 20) == ESP_ERR_TIMEOUT && now - t0 == 20);
    };
    assert(camera_open() == ESP_OK && live == 2);
    worker(nullptr);
    assert(!worker && !delay_hook && complete.given && returned == 2);
    camera_close();
    assert(camera_state() == CAMERA_STATE_CLOSED && !live);
    test_recovery = false;

    /* Fatal worker exit fast-fails camera_capture_still before and during polling. */
    init_result = ESP_FAIL;
    assert(camera_open() == ESP_OK);
    worker(nullptr);
    assert(camera_state() == CAMERA_STATE_ERROR);
    TickType_t t0 = now;
    assert(camera_capture_still(&still, 500) == ESP_ERR_INVALID_STATE && now == t0);
    camera_close();
    assert(camera_state() == CAMERA_STATE_CLOSED && !live);

    init_result = ESP_ERR_NOT_FOUND;
    assert(camera_open() == ESP_OK);
    worker(nullptr);
    assert(camera_state() == CAMERA_STATE_NO_DEVICE);
    t0 = now;
    assert(camera_capture_still(&still, 500) == ESP_ERR_INVALID_STATE && now == t0);
    camera_close();
    assert(camera_state() == CAMERA_STATE_CLOSED && !live);

    init_result = ESP_FAIL;
    assert(camera_open() == ESP_OK && camera_state() == CAMERA_STATE_OPENING);
    delay_hook = [](TickType_t) {
        delay_hook = nullptr;
        worker(nullptr);
    };
    t0 = now;
    assert(camera_capture_still(&still, 500) == ESP_ERR_INVALID_STATE && now - t0 == 10);
    camera_close();
    assert(camera_state() == CAMERA_STATE_CLOSED && !live);

    std::puts("PASS camera: allocation rollback, RGB565, still failure releases lease, retry/recovery, fast-fail, timeout and close");
}
