/* host_board.c — the board.h contract on Windows.
   There is no I2C, no AW9523 and no ST7789 here: the LVGL display IS the panel,
   and every finished refresh is written to frame.bin for the browser window.
   Touch comes from the browser (host_sim_post_touch), the accelerometer from the
   orientation buttons (host_sim_set_orientation); the rotation debounce stays in
   ui_shell.c, so the simulator exercises the same logic the board runs. */
#include "board.h"
#include "host_os.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_timer.h"
#include "host_sim.h"

static uint16_t s_pixels[BOARD_LCD_WIDTH * BOARD_LCD_HEIGHT];
static volatile LONG s_frame_seq;
static lv_display_t *s_display;

/* ---- touch: a small queue drained on every LVGL indev read ---- */
typedef struct {
    int x;
    int y;
    int down;
} touch_event_t;

static touch_event_t s_queue[64];
static int s_qhead;
static int s_qtail;
static CRITICAL_SECTION s_touch_lock;
static bool s_pressed;
static int s_x;
static int s_y;
static int s_release_countdown;

void host_sim_post_touch(int x, int y, bool down)
{
    EnterCriticalSection(&s_touch_lock);
    const int next = (s_qtail + 1) % (int)(sizeof(s_queue) / sizeof(s_queue[0]));
    if (next != s_qhead) {
        s_queue[s_qtail].x = x;
        s_queue[s_qtail].y = y;
        s_queue[s_qtail].down = down ? 1 : 0;
        s_qtail = next;
    }
    LeaveCriticalSection(&s_touch_lock);
}

static bool touch_pop(touch_event_t *out)
{
    bool got = false;
    EnterCriticalSection(&s_touch_lock);
    if (s_qhead != s_qtail) {
        *out = s_queue[s_qhead];
        s_qhead = (s_qhead + 1) % (int)(sizeof(s_queue) / sizeof(s_queue[0]));
        got = true;
    }
    LeaveCriticalSection(&s_touch_lock);
    return got;
}

/* ---- accelerometer: the orientation asked for from the browser ---- */
static volatile LONG s_want_orient; /* 0 = none, otherwise orientation + 1 */

void host_sim_set_orientation(int orientation)
{
    if (orientation < 0 || orientation > 3) orientation = 0;
    InterlockedExchange(&s_want_orient, orientation + 1);
}

bool board_accel_ready(void) { return true; }

bool board_accel_poll(board_orient_t *candidate)
{
    const LONG want = InterlockedCompareExchange(&s_want_orient, 0, 0);
    if (want <= 0) return false;
    if (candidate) *candidate = (board_orient_t)(want - 1);
    return true;
}

bool board_accel_recover(void) { return true; }

void board_accel_on_changed(board_accel_changed_cb callback) { (void)callback; }

/* ---- I2C: nothing to serialize on the host ---- */

/* LVGL's clock must not come from the firmware's 2 ms tick timer: on the board that
   timer is exact, but Windows' Sleep cannot hold a 2 ms cadence (this host manages
   a few hundred callbacks a second, so LVGL's time base would run several times
   slower than real time and a 16 ms refresh period would take tens of ms). Sourcing
   lv_tick_get() from the same QPC clock the rest of the simulator paces with keeps
   LVGL's timers in real milliseconds; ui_shell.c's lv_tick_inc(2) then simply becomes
   the no-op it is when a tick callback is set. */
static uint32_t host_tick_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }


/* ---- physical keys: browser / sim_ctl pulse edges into board_keys_poll ----
   Short pulse (host_sim_post_key): rising edge only, level stays 0 → shell short.
   Hold (host_sim_post_key_hold): level FIRST, then rising edge, held until deadline;
   falling edge latched for board_keys_released().
   All readers take s_key_lock so ui_keys_tick never sees edge with level==0 mid-post
   (that race fired keys_short → camera_capture blocked the long-press window). */
static volatile LONG s_key_edges;
static volatile LONG s_key_level;
static volatile LONG s_key_released;
static CRITICAL_SECTION s_key_lock;
static bool s_key_lock_ready;
static uint32_t s_hold_mask;
static int64_t s_hold_deadline_us; /* 0 = no timed hold active */

static void keys_ensure_lock(void)
{
    if (s_key_lock_ready) return;
    InitializeCriticalSection(&s_key_lock);
    s_key_lock_ready = true;
}

/* Caller must hold s_key_lock. */
static void keys_expire_hold_locked(void)
{
    if (s_hold_deadline_us == 0) return;
    if (esp_timer_get_time() < s_hold_deadline_us) return;
    const uint32_t falling = s_hold_mask & (uint32_t)s_key_level;
    s_key_level = (LONG)((uint32_t)s_key_level & ~s_hold_mask);
    if (falling) s_key_released = (LONG)((uint32_t)s_key_released | falling);
    s_hold_mask = 0;
    s_hold_deadline_us = 0;
}

void host_sim_post_key(uint32_t mask)
{
    if (mask == 0) return;
    keys_ensure_lock();
    EnterCriticalSection(&s_key_lock);
    s_key_edges = (LONG)((uint32_t)s_key_edges | mask);
    LeaveCriticalSection(&s_key_lock);
}

void host_sim_post_key_hold(uint32_t mask, uint32_t hold_ms)
{
    if (mask == 0) return;
    if (hold_ms == 0) {
        host_sim_post_key(mask);
        return;
    }
    keys_ensure_lock();
    EnterCriticalSection(&s_key_lock);
    /* Level before edge: shell treats (down && !level) as an immediate short. */
    s_key_level = (LONG)((uint32_t)s_key_level | mask);
    s_key_edges = (LONG)((uint32_t)s_key_edges | mask);
    s_hold_mask |= mask;
    s_hold_deadline_us = esp_timer_get_time() + (int64_t)hold_ms * 1000;
    LeaveCriticalSection(&s_key_lock);
}

void board_keys_init(void)
{
    keys_ensure_lock();
}

uint32_t board_keys_level(void)
{
    keys_ensure_lock();
    EnterCriticalSection(&s_key_lock);
    keys_expire_hold_locked();
    const uint32_t level = (uint32_t)s_key_level;
    LeaveCriticalSection(&s_key_lock);
    return level;
}

uint32_t board_keys_poll(void)
{
    keys_ensure_lock();
    EnterCriticalSection(&s_key_lock);
    keys_expire_hold_locked();
    const uint32_t edges = (uint32_t)s_key_edges;
    s_key_edges = 0;
    LeaveCriticalSection(&s_key_lock);
    return edges;
}

uint32_t board_keys_released(void)
{
    keys_ensure_lock();
    EnterCriticalSection(&s_key_lock);
    keys_expire_hold_locked();
    const uint32_t released = (uint32_t)s_key_released;
    s_key_released = 0;
    LeaveCriticalSection(&s_key_lock);
    return released;
}

void board_init(void)
{
    InitializeCriticalSection(&s_touch_lock);
    lv_tick_set_cb(host_tick_ms);
    board_keys_init();
}

i2c_master_bus_handle_t board_i2c_bus(void) { return NULL; }
i2c_master_dev_handle_t board_aw9523(void) { return NULL; }
void board_i2c_lock(void) {}
void board_i2c_unlock(void) {}

/* ---- panel stand-ins ---- */
static struct esp_lcd_panel_t s_panel;
static struct esp_lcd_panel_io_t s_io;

esp_lcd_panel_handle_t board_lcd_panel(void) { return &s_panel; }
esp_lcd_panel_io_handle_t board_lcd_io(void) { return &s_io; }

esp_err_t esp_lcd_panel_swap_xy(esp_lcd_panel_handle_t panel, int swap_axes)
{
    (void)panel;
    (void)swap_axes;
    return ESP_OK;
}

esp_err_t esp_lcd_panel_mirror(esp_lcd_panel_handle_t panel, int mirror_x, int mirror_y)
{
    (void)panel;
    (void)mirror_x;
    (void)mirror_y;
    return ESP_OK;
}

/* ---- display: rendering, capture, presentation ---- */

/* The board has one panel and no frame buffer of its own; here the browser is the
   panel, so a finished refresh has to reach frame.bin. Two pieces separate
   rendering from presentation:

     * a capture, taken in the LVGL thread at LV_EVENT_REFR_READY, so the presenter
       never reads a half-composited buffer;
     * a presenter thread that publishes on a fixed grid at the locked rate
       (--fps, default 60), so the browser sees a 60 Hz stream instead of the
       ~23 fps that "one file write per LVGL refresh" measured on the host.

   LVGL runs its refresh timer unconditionally and sends REFR_READY even when
   nothing was invalidated, so a capture whose pixels and header match the last
   published frame is dropped rather than rewritten: an idle screen then writes
   nothing at all (153 KB per frame would otherwise be ~9 MB/s of pointless I/O). */
static uint16_t s_capture[BOARD_LCD_WIDTH * BOARD_LCD_HEIGHT];
static uint16_t s_out[BOARD_LCD_WIDTH * BOARD_LCD_HEIGHT];
static uint16_t s_last[BOARD_LCD_WIDTH * BOARD_LCD_HEIGHT];
static CRITICAL_SECTION s_frame_lock;
static volatile LONG s_capture_ready;
static int s_capture_w;
static int s_capture_h;
static int s_lock_fps = 60; /* 0 = unpaced */
static bool s_probe;       /* --fps-probe: publish every slot regardless of change */
static int s_pub_header[7]; /* the header the frame in s_last was published with */
static int s_last_w;
static int s_last_h;
static bool s_have_last;

void host_sim_set_fps(int fps) { s_lock_fps = fps > 0 ? fps : 0; }
void host_sim_set_fps_probe(bool on) { s_probe = on; }

/* --fps-probe diagnostics: captures in (REFR_READY), frames out, and how long the
   file write itself takes. Printed once a second so sim.log answers "why is it not
   reaching the locked rate?" without a debugger. */
static volatile LONG s_refr_events;
static volatile LONG s_publish_ok;
static volatile LONG s_publish_fail;
static volatile LONG s_write_us;

static size_t frame_bytes(lv_display_t *display, int *out_w, int *out_h)
{
    const int w = (int)lv_display_get_horizontal_resolution(display);
    const int h = (int)lv_display_get_vertical_resolution(display);
    if (w <= 0 || h <= 0 || (size_t)w * (size_t)h > sizeof(s_capture) / sizeof(s_capture[0])) return 0;
    *out_w = w;
    *out_h = h;
    return (size_t)w * (size_t)h * sizeof(uint16_t);
}

static void on_refresh_ready(lv_event_t *event)
{
    int w = 0;
    int h = 0;
    const size_t bytes = frame_bytes(lv_event_get_target(event), &w, &h);
    if (bytes == 0) return;

    /* A live counter in the corner pixels of --fps-probe: every capture then differs,
       which both keeps the stream publishing and makes 60 fps visible in the browser
       (the panel is not being redrawn, the pace is being measured). */
    static unsigned s_stamp;

    EnterCriticalSection(&s_frame_lock);
    memcpy(s_capture, s_pixels, bytes);
    if (s_probe) {
        ++s_stamp;
        for (int i = 0; i < 16; i++) s_capture[i] = (uint16_t)((s_stamp + (unsigned)i * 4099u) * 7919u);
    }
    s_capture_w = w;
    s_capture_h = h;
    LeaveCriticalSection(&s_frame_lock);
    /* Marked ready only once the capture is complete; the presenter still takes the
       lock for its own copy, so neither side ever reads a torn buffer. */
    InterlockedExchange(&s_capture_ready, 1);
    InterlockedIncrement(&s_refr_events);
}

/* Written atomically (tmp + rename): the browser may read frame.bin at any moment
   and must never see a half-written file. Called with s_lock_fps != 0. */
static void write_frame(const int header[7])
{
    char tmp[MAX_PATH];
    char final[MAX_PATH];
    snprintf(tmp, sizeof(tmp), "%s/frame.bin.tmp", host_sim_dir());
    snprintf(final, sizeof(final), "%s/frame.bin", host_sim_dir());

    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    FILE *f = fopen(tmp, "wb");
    if (!f) {
        InterlockedIncrement(&s_publish_fail);
        return;
    }
    const uint32_t seq = (uint32_t)InterlockedIncrement(&s_frame_seq);
    char magic[4] = { 'B', 'X', '3', 'F' };
    const uint32_t fields[7] = { (uint32_t)header[0], (uint32_t)header[1], seq,        (uint32_t)header[3],
                                 (uint32_t)header[4], (uint32_t)header[5], (uint32_t)header[6] };
    fwrite(magic, 1, 4, f);
    fwrite(fields, sizeof(uint32_t), 7, f);
    fwrite(s_out, sizeof(uint16_t), (size_t)header[0] * (size_t)header[1], f);
    fclose(f);

    /* The reader (browser or server) may hold frame.bin open at this instant, and on
       Windows a rename onto an open file fails with a sharing violation -- the frame
       would vanish without a trace. Retry briefly, then count it as a dropped frame. */
    bool moved = false;
    DWORD move_err = 0;
    for (int attempt = 0; attempt < 5 && !moved; attempt++) {
        moved = MoveFileExA(tmp, final, MOVEFILE_REPLACE_EXISTING) != 0;
        if (!moved) {
            move_err = GetLastError();
            Sleep(1);
        }
    }
    if (moved) {
        InterlockedIncrement(&s_publish_ok);
    } else {
        static int s_move_err_printed;
        if (!s_move_err_printed) {
            s_move_err_printed = 1;
            fprintf(stderr, "write_frame: MoveFileEx(%s -> %s) failed err=%lu\n", tmp, final,
                    (unsigned long)move_err);
        }
        InterlockedIncrement(&s_publish_fail);
        DeleteFileA(tmp);
    }

    QueryPerformanceCounter(&t1);
    InterlockedExchangeAdd(&s_write_us, (LONG)((t1.QuadPart - t0.QuadPart) * 1000000 / freq.QuadPart));
}

/* Takes the newest capture and publishes it if anything changed. The file write
   itself happens outside the lock, so the LVGL thread only ever waits for a
   memcpy. */
static void publish_capture(void)
{
    int w = 0;
    int h = 0;
    EnterCriticalSection(&s_frame_lock);
    const bool ready = InterlockedCompareExchange(&s_capture_ready, 0, 0) != 0;
    if (ready) {
        w = s_capture_w;
        h = s_capture_h;
        /* Cleared before the copy: a refresh landing meanwhile is published on the
           next tick instead of being swallowed here. */
        InterlockedExchange(&s_capture_ready, 0);
        memcpy(s_out, s_capture, (size_t)w * (size_t)h * sizeof(uint16_t));
    }
    LeaveCriticalSection(&s_frame_lock);
    if (!ready) {
        /* Header-only change (e.g. the Wi-Fi state bits in flags) with no LVGL
           refresh: republish the last pixels so frame.bin readers still see it. */
        if (!s_have_last) return;
        int pg = 0, ori = 0, md = 0, fl = 0;
        host_sim_status(&pg, &ori, &md, &fl);
        if (fl == s_pub_header[5] && pg == s_pub_header[3] && ori == s_pub_header[4] && md == s_pub_header[6])
            return;
        w = s_last_w;
        h = s_last_h;
        memcpy(s_out, s_last, (size_t)w * (size_t)h * sizeof(uint16_t));
    }

    int page = 0;
    int orientation = 0;
    int mode = 0;
    int flags = 0;
    host_sim_status(&page, &orientation, &mode, &flags);
    int header[7] = { w, h, 0, page, orientation, flags, mode };

    if (!s_probe && s_have_last && s_last_w == w && s_last_h == h &&
        memcmp(s_last, s_out, (size_t)w * (size_t)h * sizeof(uint16_t)) == 0) {
        bool same = true;
        for (int i = 0; i < 7; i++) {
            if (i != 2 && s_pub_header[i] != header[i]) same = false; /* index 2 = seq */
        }
        if (same) return;
    }

    write_frame(header);
    memcpy(s_last, s_out, (size_t)w * (size_t)h * sizeof(uint16_t));
    memcpy(s_pub_header, header, sizeof(header));
    s_last_w = w;
    s_last_h = h;
    s_have_last = true;
}

/* --fps-probe: one line a second into sim.log, so an under-rate is diagnosable
   without a debugger: captures in, frames actually published, write cost. */
static void report_probe_stats(long long now, long long freq)
{
    if (!s_probe) return;
    static long long s_next_report;
    static LONG s_last_refr;
    static LONG s_last_ok;
    static LONG s_last_fail;
    static LONG s_last_write_us;
    if (s_next_report == 0) s_next_report = now + freq;

    if (now < s_next_report) return;
    const long long window = now + freq - s_next_report;
    s_next_report = now + freq;
    const LONG refr = InterlockedCompareExchange(&s_refr_events, 0, 0);
    const LONG ok = InterlockedCompareExchange(&s_publish_ok, 0, 0);
    const LONG fail = InterlockedCompareExchange(&s_publish_fail, 0, 0);
    const LONG write_us = InterlockedExchange(&s_write_us, 0);
    printf("[fps-probe] captures=%ld published=%ld failed=%ld write_avg=%.2f ms loop=%d/s tick=%d/s (window %.0f ms)\n",
           (long)(refr - s_last_refr), (long)(ok - s_last_ok), (long)(fail - s_last_fail),
           ok > s_last_ok ? (double)write_us / (double)(ok - s_last_ok) / 1000.0 : 0.0,
           host_platform_loop_rate(), host_platform_tick_rate(), (double)window * 1000.0 / (double)freq);
    s_last_refr = refr;
    s_last_ok = ok;
    s_last_fail = fail;
    s_last_write_us = write_us;
}

/* Absolute-deadline pacing: `next` advances by one period per published frame, so
   the grid never drifts even when a write or a host hiccup runs late. The last
   ~1 ms before a deadline is spun on (timeBeginPeriod(1) already makes Sleep
   accurate to about that), which is what keeps the interval at 16.7 ms rather
   than 15-18 ms. */
static DWORD WINAPI presenter_proc(LPVOID param)
{
    (void)param;
    LARGE_INTEGER freq;
    LARGE_INTEGER now;
    QueryPerformanceFrequency(&freq);
    const long long period = s_lock_fps > 0 ? freq.QuadPart / s_lock_fps : 0;
    QueryPerformanceCounter(&now);
    long long next = now.QuadPart;

    while (!host_sim_should_quit()) {
        QueryPerformanceCounter(&now);
        report_probe_stats(now.QuadPart, freq.QuadPart);

        if (InterlockedCompareExchange(&s_capture_ready, 0, 0) == 0) {
            Sleep(1); /* nothing new to show */
            continue;
        }
        if (period == 0) {
            publish_capture();
            continue;
        }
        if (now.QuadPart < next) {
            /* Wait for the slot deadline. One long Sleep overshoots by several ms under
               load, which shows up as a late frame followed by a catch-up frame, so the
               last few ms are waited in 1 ms steps and the final ~0.4 ms is spun on --
               Windows gives a ~1 ms Sleep here because sim_main.c asked for it. */
            const long long remain_us = (next - now.QuadPart) * 1000000 / freq.QuadPart;
            if (remain_us > 2500) {
                Sleep((DWORD)((remain_us - 2000) / 1000));
            } else if (remain_us > 400) {
                Sleep(1);
            } else {
                YieldProcessor();
            }
            continue;
        }
        publish_capture();
        next += period;
        QueryPerformanceCounter(&now);
        if (now.QuadPart - next > period * 4) next = now.QuadPart + period; /* far behind: re-base */
    }
    return 0;
}

void board_lcd_bind(lv_display_t *display)
{
    s_display = display;
    InitializeCriticalSection(&s_frame_lock);
    lv_display_add_event_cb(display, on_refresh_ready, LV_EVENT_REFR_READY, NULL);
    CreateThread(NULL, 262144, presenter_proc, NULL, 0, NULL);
}

void board_lcd_flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    const int w = (int)lv_display_get_horizontal_resolution(display);
    const size_t row_bytes = (size_t)lv_area_get_width(area) * 2;
    for (int32_t y = area->y1; y <= area->y2; y++) {
        memcpy(&s_pixels[(size_t)y * (size_t)w + (size_t)area->x1], pixels, row_bytes);
        pixels += row_bytes;
    }
    /* The board hands the chunk to DMA and waits in flush_wait; here the copy is
       the transfer, so the buffer is free immediately. */
    lv_display_flush_ready(display);
}

bool board_lcd_wait_idle(void) { return true; }

void board_lcd_flush_wait(void) {}

void *board_lcd_alloc(size_t size) { return host_aligned_alloc(64, size); }

/* ---- touch ---- */

void board_touch_set_orientation(board_orient_t orientation) { (void)orientation; }

bool board_touch_pressed(void) { return s_pressed; }

void board_touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    if (!data) return;

    touch_event_t event;
    while (touch_pop(&event)) {
        if (event.down) {
            s_pressed = true;
            s_x = event.x;
            s_y = event.y;
            s_release_countdown = 0;
        } else if (s_pressed) {
            /* Report the press a couple more reads so a click that arrives between
               two indev polls is still seen as a click and not as a lost tap. */
            s_release_countdown = 2;
        }
    }
    if (s_pressed && s_release_countdown > 0 && --s_release_countdown == 0) s_pressed = false;

    data->point.x = s_x;
    data->point.y = s_y;
    data->state = s_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
