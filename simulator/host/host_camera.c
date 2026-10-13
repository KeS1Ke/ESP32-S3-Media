/* host_camera.c — host-side camera.h backend for the BOX3 simulator.
 *
 * Chosen at runtime by BX3_CAM:
 *   pattern          (default) deterministic moving colour bars + seq
 *   file:<dir>       cycle JPEG/PNG from <dir> via image_decode_file
 *   v4l2:/dev/videoN optional; box has no V4L2, falls back to NO_DEVICE
 *
 * Pattern colour map (RGB565 little-endian, CAMERA_FRAME_W×CAMERA_FRAME_H):
 *   Eight vertical bars, each BAR_W = CAMERA_FRAME_W/8 = 40 px wide.
 *   Left→right at seq==0 (column centres x = 20,60,100,140,180,220,260,300):
 *     bar0 WHITE   0xFFFF
 *     bar1 YELLOW  0xFFE0
 *     bar2 CYAN    0x07FF
 *     bar3 GREEN   0x07E0
 *     bar4 MAGENTA 0xF81F
 *     bar5 RED     0xF800
 *     bar6 BLUE    0x001F
 *     bar7 BLACK   0x0000
 *   Horizontal scroll: bar at column x is ((x + (seq % CAMERA_FRAME_W)) / BAR_W) % 8.
 *   So at seq=0: pixel (20,120)=WHITE, (60,120)=YELLOW, (0,0)=WHITE.
 *   A 1-px black crosshair marks the geometric centre (160,120) for smoke checks.
 *
 * Stands in for the target's DVP/GC0308 backend (camera_dvp.c); same
 * camera.h contract, so still capture is RGB565 (is_jpeg=false) and the
 * capture path encodes JPEG.
 *
 * Double-buffer. camera_grab / camera_release must not nest. Thread mirrors
 * host_media (CreateThread + Sleep). host_sim_cam_unplug → NO_DEVICE (GC0308 not ready);
 * host_sim_cam_plug recovers STREAMING when open.
 */
#include "camera.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "host_os.h"
#include "host_sim.h"
#include "media_internal.h"

#define CAM_BAR_W (CAMERA_FRAME_W / 8)
#define CAM_FRAME_US 33000 /* ~30 fps target; harness accepts ≥10 */

enum { CAM_MODE_PATTERN = 0, CAM_MODE_FILE = 1, CAM_MODE_V4L2 = 2 };

static const uint16_t s_bar_colours[8] = {
    0xFFFF, /* WHITE   */
    0xFFE0, /* YELLOW  */
    0x07FF, /* CYAN    */
    0x07E0, /* GREEN   */
    0xF81F, /* MAGENTA */
    0xF800, /* RED     */
    0x001F, /* BLUE    */
    0x0000, /* BLACK   */
};

static CRITICAL_SECTION s_lock;
static bool s_lock_ready;
static HANDLE s_thread;
static volatile LONG s_run;
static volatile LONG s_want_open;   /* 1 while camera_open has been called */
static volatile LONG s_plugged;    /* 0 after cam unplug */
static volatile LONG s_state;      /* camera_state_t */
static volatile LONG s_fps_x10;

static uint16_t *s_buf[2];
static int s_front;                /* -1 none, else 0/1 published */
static int s_held;                 /* -1 free, else buffer held by grab */
static uint32_t s_seq;
static int64_t s_ts_us;

static int s_mode;
static char s_backend[32];
static char s_file_dir[MAX_PATH];
static char s_file_paths[32][MAX_PATH];
static int s_file_n;
static int s_file_idx;
static uint16_t *s_file_frame;     /* last decoded still for file mode */
static int s_file_w, s_file_h;

static void cam_ensure_lock(void)
{
    if (s_lock_ready) return;
    InitializeCriticalSection(&s_lock);
    s_lock_ready = true;
    InterlockedExchange(&s_plugged, 1);
    InterlockedExchange(&s_state, (LONG)CAMERA_STATE_CLOSED);
    s_front = -1;
    s_held = -1;
}

static void paint_pattern(uint16_t *dst, uint32_t seq)
{
    const int scroll = (int)(seq % (uint32_t)CAMERA_FRAME_W);
    for (int y = 0; y < CAMERA_FRAME_H; y++) {
        uint16_t *row = dst + y * CAMERA_FRAME_W;
        for (int x = 0; x < CAMERA_FRAME_W; x++) {
            const int bar = ((x + scroll) / CAM_BAR_W) % 8;
            row[x] = s_bar_colours[bar];
        }
    }
    /* Centre crosshair (1 px) — always black so tests can find the midpoint. */
    dst[120 * CAMERA_FRAME_W + 160] = 0x0000;
    if (160 + 1 < CAMERA_FRAME_W) dst[120 * CAMERA_FRAME_W + 161] = 0x0000;
    if (120 + 1 < CAMERA_FRAME_H) dst[121 * CAMERA_FRAME_W + 160] = 0x0000;
}

static void scan_file_dir(void)
{
    s_file_n = 0;
    if (s_file_dir[0] == '\0') return;
    char pattern[MAX_PATH + 8];
    snprintf(pattern, sizeof(pattern), "%s/*", s_file_dir);
    WIN32_FIND_DATAA found;
    HANDLE h = FindFirstFileA(pattern, &found);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const char *name = found.cFileName;
        const char *dot = strrchr(name, '.');
        if (!dot) continue;
        if (host_strcasecmp(dot, ".jpg") != 0 && host_strcasecmp(dot, ".jpeg") != 0 &&
            host_strcasecmp(dot, ".png") != 0 && host_strcasecmp(dot, ".bmp") != 0) {
            continue;
        }
        if (s_file_n >= (int)(sizeof(s_file_paths) / sizeof(s_file_paths[0]))) break;
        snprintf(s_file_paths[s_file_n], sizeof(s_file_paths[0]), "%s/%s", s_file_dir, name);
        s_file_n++;
    } while (FindNextFileA(h, &found));
    FindClose(h);
}

static bool paint_file(uint16_t *dst)
{
    if (s_file_n <= 0) {
        paint_pattern(dst, s_seq);
        return false;
    }
    if (!s_file_frame) {
        s_file_frame = (uint16_t *)heap_caps_malloc(CAMERA_FRAME_W * CAMERA_FRAME_H * 2, 0);
        if (!s_file_frame) {
            paint_pattern(dst, s_seq);
            return false;
        }
    }
    const char *path = s_file_paths[s_file_idx % s_file_n];
    s_file_idx++;
    char info[64];
    int ow = 0, oh = 0;
    if (!image_decode_file(path, s_file_frame, CAMERA_FRAME_W, CAMERA_FRAME_H, &ow, &oh, info,
                           sizeof(info))) {
        paint_pattern(dst, s_seq);
        return false;
    }
    s_file_w = ow > 0 ? ow : CAMERA_FRAME_W;
    s_file_h = oh > 0 ? oh : CAMERA_FRAME_H;
    memset(dst, 0, CAMERA_FRAME_W * CAMERA_FRAME_H * 2);
    const int copy_w = s_file_w < CAMERA_FRAME_W ? s_file_w : CAMERA_FRAME_W;
    const int copy_h = s_file_h < CAMERA_FRAME_H ? s_file_h : CAMERA_FRAME_H;
    for (int y = 0; y < copy_h; y++) {
        memcpy(dst + y * CAMERA_FRAME_W, s_file_frame + y * CAMERA_FRAME_W, (size_t)copy_w * 2);
    }
    return true;
}

static void publish_frame(uint16_t *pixels)
{
    EnterCriticalSection(&s_lock);
    int back = 0;
    if (s_front == 0) back = 1;
    else if (s_front == 1) back = 0;
    else back = 0;
    if (s_held == back) back = 1 - back;
    memcpy(s_buf[back], pixels, CAMERA_FRAME_W * CAMERA_FRAME_H * sizeof(uint16_t));
    s_seq += 1;
    s_ts_us = esp_timer_get_time();
    s_front = back;
    LeaveCriticalSection(&s_lock);
}

static DWORD WINAPI camera_proc(LPVOID arg)
{
    (void)arg;
    uint16_t *scratch = (uint16_t *)heap_caps_malloc(CAMERA_FRAME_W * CAMERA_FRAME_H * 2, 0);
    if (!scratch) {
        InterlockedExchange(&s_state, (LONG)CAMERA_STATE_ERROR);
        return 1;
    }

    int64_t window_start = esp_timer_get_time();
    int frames_in_window = 0;

    while (InterlockedCompareExchange(&s_run, 0, 0) != 0) {
        const int want = InterlockedCompareExchange(&s_want_open, 0, 0) != 0;
        const int plugged = InterlockedCompareExchange(&s_plugged, 0, 0) != 0;

        if (!want) {
            InterlockedExchange(&s_state, (LONG)CAMERA_STATE_CLOSED);
            Sleep(20);
            continue;
        }

        if (!plugged) {
            InterlockedExchange(&s_state, (LONG)CAMERA_STATE_NO_DEVICE);
            Sleep(20);
            continue;
        }

        if (s_mode == CAM_MODE_V4L2) {
            /* Box has no /dev/video*; keep NO_DEVICE so tests can exercise the path. */
            InterlockedExchange(&s_state, (LONG)CAMERA_STATE_NO_DEVICE);
            Sleep(50);
            continue;
        }

        const LONG st = InterlockedCompareExchange(&s_state, 0, 0);
        if (st == (LONG)CAMERA_STATE_OPENING || st == (LONG)CAMERA_STATE_CLOSED ||
            st == (LONG)CAMERA_STATE_NO_DEVICE) {
            InterlockedExchange(&s_state, (LONG)CAMERA_STATE_STREAMING);
        }

        if (s_mode == CAM_MODE_FILE) {
            paint_file(scratch);
        } else {
            uint32_t seq_now;
            EnterCriticalSection(&s_lock);
            seq_now = s_seq;
            LeaveCriticalSection(&s_lock);
            paint_pattern(scratch, seq_now);
        }
        publish_frame(scratch);
        frames_in_window++;

        const int64_t now = esp_timer_get_time();
        if (now - window_start >= 1000000) {
            InterlockedExchange(&s_fps_x10, (LONG)(frames_in_window * 10));
            frames_in_window = 0;
            window_start = now;
        }
        Sleep(CAM_FRAME_US / 1000);
    }

    free(scratch);
    return 0;
}

static void parse_bx3_cam(void)
{
    const char *env = getenv("BX3_CAM");
    s_mode = CAM_MODE_PATTERN;
    snprintf(s_backend, sizeof(s_backend), "%s", "host-pattern");
    s_file_dir[0] = '\0';
    if (!env || env[0] == '\0' || strcmp(env, "pattern") == 0) return;
    if (strncmp(env, "file:", 5) == 0) {
        s_mode = CAM_MODE_FILE;
        snprintf(s_backend, sizeof(s_backend), "%s", "host-file");
        snprintf(s_file_dir, sizeof(s_file_dir), "%s", env + 5);
        scan_file_dir();
        printf("box3_cam: file backend dir=%s (%d images)\n", s_file_dir, s_file_n);
        return;
    }
    if (strncmp(env, "v4l2:", 5) == 0 || strncmp(env, "v4l2", 4) == 0) {
        s_mode = CAM_MODE_V4L2;
        snprintf(s_backend, sizeof(s_backend), "%s", "host-v4l2");
        printf("box3_cam: v4l2 requested (%s) — no device on this host, NO_DEVICE\n", env);
        return;
    }
    printf("box3_cam: unknown BX3_CAM=%s, using pattern\n", env);
}

static bool ensure_buffers(void)
{
    for (int i = 0; i < 2; i++) {
        if (!s_buf[i]) {
            s_buf[i] = (uint16_t *)heap_caps_malloc(CAMERA_FRAME_W * CAMERA_FRAME_H * 2, 0);
            if (!s_buf[i]) return false;
            memset(s_buf[i], 0, CAMERA_FRAME_W * CAMERA_FRAME_H * 2);
        }
    }
    return true;
}

static void start_thread_if_needed(void)
{
    if (InterlockedCompareExchange(&s_run, 0, 0) != 0) return;
    parse_bx3_cam();
    if (!ensure_buffers()) {
        InterlockedExchange(&s_state, (LONG)CAMERA_STATE_ERROR);
        return;
    }
    InterlockedExchange(&s_run, 1);
    s_thread = CreateThread(NULL, 32768, camera_proc, NULL, 0, NULL);
    if (!s_thread) {
        InterlockedExchange(&s_run, 0);
        InterlockedExchange(&s_state, (LONG)CAMERA_STATE_ERROR);
        printf("box3_cam: failed to start camera thread\n");
    }
}

esp_err_t camera_open(void)
{
    cam_ensure_lock();
    start_thread_if_needed();
    InterlockedExchange(&s_want_open, 1);
    if (InterlockedCompareExchange(&s_plugged, 0, 0) == 0) {
        InterlockedExchange(&s_state, (LONG)CAMERA_STATE_NO_DEVICE);
        return ESP_OK;
    }
    if (s_mode == CAM_MODE_V4L2) {
        InterlockedExchange(&s_state, (LONG)CAMERA_STATE_NO_DEVICE);
        return ESP_OK;
    }
    InterlockedExchange(&s_state, (LONG)CAMERA_STATE_OPENING);
    return ESP_OK;
}

void camera_close(void)
{
    cam_ensure_lock();
    InterlockedExchange(&s_want_open, 0);
    EnterCriticalSection(&s_lock);
    s_front = -1;
    /* Do not clear s_held: ui_camera's timer may still hold the last preview
       pixels until the next PAGE_CAMERA enter calls release_held(). */
    LeaveCriticalSection(&s_lock);
    InterlockedExchange(&s_state, (LONG)CAMERA_STATE_CLOSED);
}

camera_state_t camera_state(void)
{
    cam_ensure_lock();
    return (camera_state_t)InterlockedCompareExchange(&s_state, 0, 0);
}

void camera_info(camera_info_t *out)
{
    if (!out) return;
    cam_ensure_lock();
    out->backend = s_backend[0] ? s_backend : "host-pattern";
    out->src_w = CAMERA_FRAME_W;
    out->src_h = CAMERA_FRAME_H;
    if (s_mode == CAM_MODE_FILE && s_file_w > 0) {
        out->src_w = s_file_w;
        out->src_h = s_file_h;
    }
    out->fps_x10 = (int)InterlockedCompareExchange(&s_fps_x10, 0, 0);
}

bool camera_grab(camera_frame_t *out, uint32_t last_seq)
{
    if (!out) return false;
    cam_ensure_lock();
    EnterCriticalSection(&s_lock);
    if (s_held >= 0 || s_front < 0 || s_seq <= last_seq) {
        LeaveCriticalSection(&s_lock);
        return false;
    }
    /* Design forbids grab-without-release; ui_camera.c currently grabs the next
       frame before releasing the previous one. Accept a replace so the preview
       keeps streaming instead of wedging after the first frame. */
    s_held = s_front;
    out->pixels = s_buf[s_front];
    out->width = CAMERA_FRAME_W;
    out->height = CAMERA_FRAME_H;
    out->seq = s_seq;
    out->ts_us = s_ts_us;
    LeaveCriticalSection(&s_lock);
    return true;
}

void camera_release(const camera_frame_t *frame)
{
    cam_ensure_lock();
    EnterCriticalSection(&s_lock);
    /* Only drop the hold when the caller releases the buffer it actually owns.
       ui_camera grabs the next frame before releasing the previous one; a blanket
       clear would let publish overwrite the live preview buffer. */
    if (s_held >= 0) {
        if (!frame || frame->pixels == s_buf[s_held]) s_held = -1;
    }
    LeaveCriticalSection(&s_lock);
}

esp_err_t camera_capture_still(camera_still_t *out, int timeout_ms)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    cam_ensure_lock();
    memset(out, 0, sizeof(*out));

    const int64_t deadline = esp_timer_get_time() + (int64_t)(timeout_ms > 0 ? timeout_ms : 1000) * 1000;
    uint16_t *snap = NULL;
    const size_t bytes = (size_t)CAMERA_FRAME_W * (size_t)CAMERA_FRAME_H * sizeof(uint16_t);

    for (;;) {
        if (InterlockedCompareExchange(&s_plugged, 0, 0) == 0 ||
            InterlockedCompareExchange(&s_state, 0, 0) == (LONG)CAMERA_STATE_NO_DEVICE) {
            return ESP_ERR_NOT_FOUND;
        }
        EnterCriticalSection(&s_lock);
        if (s_front >= 0 && s_seq > 0) {
            snap = (uint16_t *)malloc(bytes);
            if (snap) memcpy(snap, s_buf[s_front], bytes);
            LeaveCriticalSection(&s_lock);
            break;
        }
        LeaveCriticalSection(&s_lock);
        if (esp_timer_get_time() >= deadline) return ESP_ERR_TIMEOUT;
        Sleep(5);
    }
    if (!snap) return ESP_ERR_NO_MEM;

    out->data = (uint8_t *)snap;
    out->len = bytes;
    out->width = CAMERA_FRAME_W;
    out->height = CAMERA_FRAME_H;
    out->is_jpeg = false;
    return ESP_OK;
}

void camera_still_free(camera_still_t *still)
{
    if (!still) return;
    free(still->data);
    still->data = NULL;
    still->len = 0;
    still->width = still->height = 0;
    still->is_jpeg = false;
}

void host_sim_cam_unplug(void)
{
    cam_ensure_lock();
    InterlockedExchange(&s_plugged, 0);
    EnterCriticalSection(&s_lock);
    /* Keep buffers alive (UI may still hold a pointer); just stop publishing. */
    s_front = -1;
    LeaveCriticalSection(&s_lock);
    if (InterlockedCompareExchange(&s_want_open, 0, 0) != 0) {
        InterlockedExchange(&s_state, (LONG)CAMERA_STATE_NO_DEVICE);
    }
    printf("box3_cam: unplug -> NO_DEVICE\n");
}

void host_sim_cam_plug(void)
{
    cam_ensure_lock();
    InterlockedExchange(&s_plugged, 1);
    if (InterlockedCompareExchange(&s_want_open, 0, 0) != 0) {
        if (s_mode == CAM_MODE_V4L2) {
            InterlockedExchange(&s_state, (LONG)CAMERA_STATE_NO_DEVICE);
        } else {
            InterlockedExchange(&s_state, (LONG)CAMERA_STATE_OPENING);
        }
    }
    printf("box3_cam: plug -> recover\n");
}
