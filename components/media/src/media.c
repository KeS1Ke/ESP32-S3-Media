#include "media.h"
#include "media_internal.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <sys/stat.h>

#include "driver/gpio.h"

#include "driver/sdspi_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

static const char *TAG = "box3_media";
#define MEDIA_MAX_ITEMS 40
/* The Audio title is a single bitmap line at one fixed cell height: the same
   renderer draws Latin, CJK and JP, and a name wider than the box scrolls
   instead of wrapping or shrinking. The UI may ask for any height; the title
   area normalises it to this line. */
#define TITLE_MAX_W MEDIA_MAX_W
#define TITLE_MAX_H TEXT_TITLE_LINE_H
#define TITLE_MIN_W 64
#define TITLE_MIN_H TEXT_TITLE_LINE_H
/* The Gallery stays a single 16 px line; only the Audio title scrolls. */
#define TITLE_VIEW_H 16
/* Marquee: hold the start, scroll right at a steady rate, hold the end, then jump
   back. The holds are what make the first and last characters readable. */
#define TITLE_MARQUEE_PX_PER_SEC 24
#define TITLE_MARQUEE_HOLD_US 900000
/* The name the line was prepared from. item_t::path is 288 bytes, so this holds
   every basename the catalog can produce and the comparison that detects a track
   change is exact. */
#define TITLE_SOURCE_MAX 288
/* The Gallery puts its title 8 px from the left edge and asks for a picture box
   24 px narrower than the screen, so keeping the bar another 8 px shorter than
   that box leaves a margin on both sides in either orientation. */
#define TITLE_VIEW_INSET 8
#define KIND_AUDIO 0
#define KIND_PICTURE 1
#define KIND_VIDEO 2
#define KIND_TEXT 3

typedef struct {
    /* A FAT long name can reach 255 bytes and the scan prefixes a directory
       ("/sdcard/PICTURE"), so 240 silently dropped long names: 288 covers the
       longest dir + name pair with the separator and the terminator. */
    char path[288];
} item_t;

static item_t *catalog;
static int counts[4];
static int indexes[4];
static sdmmc_card_t *card;
static bool sd_ready;
static bool codec_ready;
/* Set only after media_start() allocated every buffer and the media task was
   created. Stays false on OOM or task-create failure so the UI can show it. */
static volatile int media_ok;
static volatile int volume_percent = 25;
/* The volume slider runs in the LVGL task and must not block it on I2C: it
   stores the target value and raises this flag for the media task to apply. */
static volatile int volume_dirty;
static int audio_state;
static int audio_index;
static audio_file_t *audio;
/* A jump (open_audio_index(flush=true)) only arms the drop; audio_slice() consumes it
   when the replacement stream's first PCM is in hand. Flushing where the jump is
   requested would throw the old track's buffered PCM away before the SD read and the
   first decode of the new file are done -- measured on hardware, that window can
   outlast the DMA ring (180 ms of silence on the first skip after a 30 min run, while
   every natural change and every other skip was clean). */
static bool audio_flush_pending;
/* Progress is published as a snapshot: the UI task must never dereference the
   decoder handle, which the media task frees on the next track change. */
static volatile int audio_position_ms_snapshot;
static volatile int audio_duration_ms_snapshot;
static char audio_detail[64] = "No SD card";
static char view_detail[72] = "No SD card";
static uint16_t *frames[2];
/* Two title buffers per page: the media task renders into the back one and LVGL
   reads the front one, so a redraw on a track change cannot tear the image the
   panel is still fetching. */
static uint16_t *audio_title[2];
static uint16_t *view_title[2];
static volatile int frame_front;
static volatile int frame_w;
static volatile int frame_h;
static volatile int frame_id;
/* Keep buffer, dimensions and serial in one snapshot across both cores. Only
   these few metadata accesses run under the lock; decoding stays outside it. */
static portMUX_TYPE frame_mux = portMUX_INITIALIZER_UNLOCKED;
/* Guards the Audio title pixels together with their box and id. The media task
   renders into the back buffer outside this lock and commits front/box/id under
   it; the UI copies the front buffer under the same lock. That is what makes a
   continuously republished marquee safe: the flip cannot land between the UI's
   geometry read and its memcpy (which would hand it half old, half new pixels),
   and a copy that does not fit fails before touching the caller's buffer, which
   is the image LVGL is displaying. No SD or font access runs inside it: the
   glyph cells are already decoded. */
static portMUX_TYPE title_mux = portMUX_INITIALIZER_UNLOCKED;
/* Which frame id each of the two frame buffers currently holds, published with
   the frame itself. Together with ui_bound_frame it lets the media task skip a
   buffer the UI is still scanning out (see wait_frame_buffer()). */
static volatile int frame_buf_id[2] = {-1, -1};
/* Frame id the UI reports as displayed, -1 when none. Written only from the UI
   task through media_view_bound(). */
static volatile int ui_bound_frame = -1;
/* Published as a pair with audio_title_front: the UI only accepts title_pixels
   when the title id it read alongside it is still current. */
static volatile int audio_title_id;
static volatile int view_title_id;
static volatile int cmd_audio;
static volatile int cmd_view;
/* Raised by media_view_halt() and consumed by the media task, which then drops
   any pending view command and disarms the page: leaving the Gallery must not
   let a command that arrived just before start a video off screen. */
static volatile int view_halt;
static volatile int box_w = 280;
static volatile int box_h = 120;
static volatile int box_serial;
static volatile int video_stop;
static volatile int video_pause;
static volatile int video_active;
static volatile int mode;
static volatile int text_page;
static volatile int text_pages = 1;
static int decoded_serial = -1;
static volatile int view_armed;
static volatile int want_video;
/* Picture decode progress, -1 when none is running. Only the media task writes
   it; the UI reads it as a plain int so a percentage never has to travel as a
   half-written string. */
static volatile int decode_progress = -1;

/* One decoded picture fetched ahead of the one on screen, plus what each frame
   buffer holds. A 1672x941 PNG costs several seconds to decode on this chip, so
   a picture the user has already seen must not be decoded twice. Only the media
   task touches these. */
static uint16_t *prefetch_buf;
static int prefetch_index = -1;
static int prefetch_failed_index = -1; /* avoid decoding a damaged next file every idle loop */
static int prefetch_target = -1;
static int prefetch_box_w, prefetch_box_h, prefetch_w, prefetch_h;
static char prefetch_info[48];
/* Set while the prefetch decode runs so media_decode_progress() can keep quiet:
   the user is looking at a finished picture, not waiting for one. */
static bool prefetch_running;
/* Set when a pending step request is exactly what the running prefetch will
   produce: the decode is then worth finishing rather than throwing away, and the
   progress it publishes is for the picture the user just asked for. */
static bool prefetch_serving_cmd;
/* Title area the Audio page can show. media_title_area() retunes it from the UI
   task, so both are only ever touched atomically. The height is the fixed line
   the title draws at; media_title_area() normalises whatever the page asks for. */
static volatile int title_w = 300;
static volatile int title_max_h = TEXT_TITLE_LINE_H;
/* Gallery keeps its own title width: title_w is retuned by the Audio page only,
   so reading it here made the Gallery bar depend on whichever page had been
   visited last (300 px on a 240 px portrait screen when entered from the menu).
   288 is the landscape value derived in media_view_request(). */
static volatile int view_title_w = 288;
static volatile int audio_title_front;
static volatile int view_title_front;
/* Geometry the pixels in the audio title's front buffer were actually drawn
   with, published with the buffer itself. title_w / title_max_h stay what the
   next draw is asked for: a retune that has not been rendered yet must not make
   the UI read the published pixels with the new stride or height. */
static volatile int audio_title_front_w = 300;
static volatile int audio_title_front_h = 16;
/* Width the pixels in the front buffer were actually drawn with, published with
   the buffer itself so a newer box request cannot make the UI read old pixels
   with the new stride. 288 is the landscape value media_start() draws first. */
static volatile int view_title_front_w = 288;
/* Set by media_view_request() and consumed by the media task, so a width change
   is redrawn even when show_view() does not run (no card, video playing). */
static volatile int view_title_dirty;
/* Set by media_title_area() and cleared by the media task, so the title buffers
   are only ever written from the media task. */
static volatile int audio_title_dirty;
/* Audio page visibility, published by the UI task. The marquee only advances
   while the page is on screen; the media task repaints from the start when it
   comes back, and a dirty flag raised while the page was hidden is not consumed
   until then. */
static volatile int audio_visible;
/* Marquee state. Only the media task touches it: the prepared line (its cells are
   already decoded, so a repaint reads no glyph from the card), the natural width
   the box is compared against, the width and offset the front buffer was
   actually drawn at, and the phase clock the steady scroll is derived from. */
static title_line_t *audio_title_line;
static int audio_title_natural_w;
static int audio_title_view_w;
static int audio_title_published_offset = -1;
static int audio_title_phase;
static int64_t audio_title_phase_us;
/* Set when the media task saw the page become visible, so the first pass after
   that starts the line over even if the box and the name did not change. */
static bool audio_title_seen;
/* Rate limit for a failed prepare, so an OOM does not retry on every 1 ms pass. */
static int64_t audio_title_fail_us;
/* Which title the buffer currently holds, so repeating the same one on every
   playlist move does not read the fonts (and the SD card) again. */
static char audio_title_source[TITLE_SOURCE_MAX] = "\x01";

/* The track name as text, for a UI that draws proportional glyphs. Odd sequence
   means the media task is mid-copy: the UI retries rather than showing half a
   name. It is not a buffer pair like the title pixels because the string is
   short, plain data and the reader copies it in one shot. */
#define AUDIO_TITLE_TEXT_MAX 64
static char audio_title_text[AUDIO_TITLE_TEXT_MAX];
static volatile int audio_title_text_seq;

typedef struct {
    i2c_master_bus_handle_t bus;
    i2c_master_dev_handle_t aw;
} media_start_t;

static media_start_t start_args;

static item_t *list_of(int kind) { return catalog + kind * MEDIA_MAX_ITEMS; }

static void paint_audio_title(const char *title);

static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static bool ext_is(const char *ext, const char *want)
{
    if (!ext) return false;
    while (*ext && *want) {
        char a = *ext >= 'A' && *ext <= 'Z' ? (char)(*ext + 32) : *ext;
        char b = *want >= 'A' && *want <= 'Z' ? (char)(*want + 32) : *want;
        if (a != b) return false;
        ++ext;
        ++want;
    }
    return *ext == 0 && *want == 0;
}

static int classify(const char *name)
{
    const char *dot = strrchr(name, '.');
    const char *ext = dot ? dot + 1 : NULL;
    if (!ext || name[0] == '.') return -1;
    if (ext_is(ext, "mp3") || ext_is(ext, "wav") || ext_is(ext, "flac")) return KIND_AUDIO;
    if (ext_is(ext, "png") || ext_is(ext, "jpg") || ext_is(ext, "jpeg") || ext_is(ext, "bmp")) return KIND_PICTURE;
    if (ext_is(ext, "avi")) return KIND_VIDEO;
    if (ext_is(ext, "txt")) return KIND_TEXT;
    return -1;
}

static int compare_items(const void *left, const void *right)
{
    return strcasecmp(base_name(((const item_t *)left)->path), base_name(((const item_t *)right)->path));
}

static void add_file(int kind, const char *dir, const char *name)
{
    if (__atomic_load_n(&counts[kind], __ATOMIC_ACQUIRE) >= MEDIA_MAX_ITEMS) return;
    item_t *item = &list_of(kind)[counts[kind]];
    int wrote = snprintf(item->path, sizeof(item->path), "%s/%s", dir, name);
    if (wrote > 0 && wrote < (int)sizeof(item->path)) {
        __atomic_fetch_add(&counts[kind], 1, __ATOMIC_RELEASE);
        return;
    }
    /* The file is dropped from the catalog, so say so instead of leaving the
       user wondering where it went (rate limited: one mount can overflow many). */
    static int64_t last_warn = -10000000;
    int64_t now = esp_timer_get_time();
    if (now - last_warn > 5000000) {
        last_warn = now;
        ESP_LOGW(TAG, "path too long, skipped: %s/%s", dir, name);
    }
}

static void scan_dir(const char *dir)
{
    DIR *handle = opendir(dir);
    if (!handle) return;
    struct dirent *entry;
    while ((entry = readdir(handle)) != NULL) {
        /* FatFS may leave d_type as DT_UNKNOWN; when it is a directory, skip. */
        if (entry->d_type == DT_DIR) continue;
        /* A name that already contains a path separator must not be joined under
           dir — that would walk out of the catalog root. */
        if (strchr(entry->d_name, '/') || strchr(entry->d_name, '\\')) continue;
        int kind = classify(entry->d_name);
        if (kind >= 0) add_file(kind, dir, entry->d_name);
    }
    closedir(handle);
}

static void scan_card(void)
{
    /* The Home page reads these from the UI task, so the reset is atomic too. */
    for (int kind = 0; kind < 4; ++kind) __atomic_store_n(&counts[kind], 0, __ATOMIC_RELEASE);
    static const char *dirs[] = {"/sdcard", "/sdcard/MUSIC", "/sdcard/PICTURE", "/sdcard/DCIM",
                                 "/sdcard/VIDEO", "/sdcard/TEXT"};
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); ++i) scan_dir(dirs[i]);
    for (int kind = 0; kind < 4; ++kind) {
        if (counts[kind] > 1) qsort(list_of(kind), (size_t)counts[kind], sizeof(item_t), compare_items);
        if (indexes[kind] >= counts[kind]) indexes[kind] = 0;
    }
    if (audio_index >= counts[KIND_AUDIO]) audio_index = 0;
    ESP_LOGI(TAG, "SD catalog: %d audio, %d pictures, %d videos, %d texts",
             counts[KIND_AUDIO], counts[KIND_PICTURE], counts[KIND_VIDEO], counts[KIND_TEXT]);
}

static void publish_audio_title(void)
{
    const char *title = "No music";
    if (!sd_ready) title = "No SD card";
    else if (counts[KIND_AUDIO] > 0) title = base_name(list_of(KIND_AUDIO)[audio_index].path);
    paint_audio_title(title);
}

static void publish_view_title(void)
{
    if (!view_title[0] || !view_title[1]) return;
    const char *title = "Gallery";
    int kind = mode == MEDIA_VIEW_PICTURE ? KIND_PICTURE : mode == MEDIA_VIEW_VIDEO ? KIND_VIDEO : KIND_TEXT;
    if (!sd_ready) title = "No SD card";
    else if (counts[kind] > 0) title = base_name(list_of(kind)[indexes[kind]].path);
    else if (mode == MEDIA_VIEW_VIDEO) title = "No video";
    else if (mode == MEDIA_VIEW_TEXT) title = "No text";
    int width = __atomic_load_n(&view_title_w, __ATOMIC_ACQUIRE);
    if (width < TITLE_MIN_W || width > TITLE_MAX_W) return;
    int back = 1 - __atomic_load_n(&view_title_front, __ATOMIC_ACQUIRE);
    text_draw_title(view_title[back], width, TITLE_VIEW_H, title);
    /* The rendered width travels with the front buffer: the UI has to bind the
       stride these pixels were drawn with, not the latest box request. Order is
       front_w -> front -> id, the pair-then-tag discipline media_view_title_copy()
       still relies on: the UI reads id first and this pair last, so a rebind
       always gets pixels and width from the same draw. (The Audio line cannot use
       it -- it republishes continuously and commits under title_mux instead.) */
    __atomic_store_n(&view_title_front_w, width, __ATOMIC_RELEASE);
    /* Flip before counting the id up: the UI only rebinds on an id change, so an
       id ahead of a front buffer that has not moved yet would hand it the back
       buffer this task paints into next. */
    __atomic_store_n(&view_title_front, back, __ATOMIC_RELEASE);
    __atomic_fetch_add(&view_title_id, 1, __ATOMIC_RELEASE);
}

/* Publish the track name as text. Only the media task calls this, from the same
   place that paints the pixel copy, so the two never disagree about the track. */
static void publish_audio_title_text(const char *title)
{
    if (!title) return;
    __atomic_fetch_add(&audio_title_text_seq, 1, __ATOMIC_ACQ_REL);
    snprintf(audio_title_text, sizeof(audio_title_text), "%s", title);
    __atomic_fetch_add(&audio_title_text_seq, 1, __ATOMIC_RELEASE);
}

/* Copy the published name out. False when every attempt landed on a copy in
   flight; the caller then has an empty string rather than a half-written one. */
static bool copy_audio_title_text(char *dst, size_t capacity)
{
    if (!dst || capacity == 0) return false;
    for (int attempt = 0; attempt < 4; ++attempt) {
        int before = __atomic_load_n(&audio_title_text_seq, __ATOMIC_ACQUIRE);
        if (before & 1) continue;
        snprintf(dst, capacity, "%s", audio_title_text);
        if (__atomic_load_n(&audio_title_text_seq, __ATOMIC_ACQUIRE) == before) return true;
    }
    dst[0] = '\0';
    return false;
}

/* Draw one viewport of the prepared line and publish it. Only the media task
   calls this, so it is the single writer of the title buffers; the back buffer is
   the one the UI is not copying, and it only becomes the front under title_mux. */
static void audio_title_paint(int width, int offset)
{
    if (!audio_title_line || !audio_title[0] || !audio_title[1]) return;
    int front = __atomic_load_n(&audio_title_front, __ATOMIC_ACQUIRE);
    int back = (front == 0 || front == 1) ? 1 - front : 0;
    text_title_render(audio_title_line, audio_title[back], width, TEXT_TITLE_LINE_H, offset);
    portENTER_CRITICAL(&title_mux);
    __atomic_store_n(&audio_title_front_w, width, __ATOMIC_RELEASE);
    __atomic_store_n(&audio_title_front_h, TEXT_TITLE_LINE_H, __ATOMIC_RELEASE);
    __atomic_store_n(&audio_title_front, back, __ATOMIC_RELEASE);
    __atomic_fetch_add(&audio_title_id, 1, __ATOMIC_RELEASE);
    portEXIT_CRITICAL(&title_mux);
}

/* The box the next draw uses, normalised the same way media_title_area() and the
   boot paint are. */
static int audio_title_box(void)
{
    int width = __atomic_load_n(&title_w, __ATOMIC_ACQUIRE);
    if (width < TITLE_MIN_W) width = TITLE_MIN_W;
    if (width > TITLE_MAX_W) width = TITLE_MAX_W;
    return width;
}

/* Make the prepared line match `title`. True when it changed, which is the
   caller's cue to restart the marquee. The glyphs are read here -- once per track
   change -- and never during a repaint; a failure (allocation, or a font that is
   momentarily unreadable) is retried at most every 2 s so a 1 ms audio pass does
   not spin on it. */
static bool audio_title_ensure(const char *title)
{
    if (!title) return false;
    if (strcmp(title, audio_title_source) == 0) return false;
    const int64_t now = esp_timer_get_time();
    if (audio_title_fail_us && now - audio_title_fail_us < 2000000) return false;
    title_line_t *fresh = text_title_prepare(title);
    if (!fresh) {
        audio_title_fail_us = now;
        return false;
    }
    audio_title_fail_us = 0;
    text_title_free(audio_title_line);
    audio_title_line = fresh;
    audio_title_natural_w = text_title_width(fresh);
    snprintf(audio_title_source, sizeof(audio_title_source), "%s", title);
    publish_audio_title_text(title);
    ESP_LOGI(TAG, "title \"%s\": %d px wide", title, audio_title_natural_w);
    return true;
}

/* Render the title at the start of the line and publish it. Called for the boot
   paint, a card mount and a track change; the marquee passes through here too
   when the name or the box changes. */
static void paint_audio_title(const char *title)
{
    if (!audio_title[0] || !audio_title[1]) return;
    const int width = audio_title_box();
    const int64_t now = esp_timer_get_time();
    audio_title_ensure(title);
    audio_title_view_w = width;
    audio_title_published_offset = 0;
    audio_title_phase = 0;
    audio_title_phase_us = now;
    audio_title_paint(width, 0);
}

/* Offset for the current phase. Holds at the start for TITLE_MARQUEE_HOLD_US,
   runs to the end at a steady TITLE_MARQUEE_PX_PER_SEC (derived from the elapsed
   time, never accumulated per pass, so a late or early pass cannot drift the
   speed), holds there, then jumps back to the start. A title that fits is a no-op
   at offset 0. */
static int title_marquee_offset(int64_t now_us, int distance)
{
    if (distance <= 0) {
        audio_title_phase = 0;
        audio_title_phase_us = now_us;
        return 0;
    }
    for (;;) {
        int64_t elapsed = now_us - audio_title_phase_us;
        if (elapsed < 0) elapsed = 0;
        if (audio_title_phase == 0) {
            if (elapsed < TITLE_MARQUEE_HOLD_US) return 0;
            audio_title_phase = 1;
            audio_title_phase_us += TITLE_MARQUEE_HOLD_US;
            continue;
        }
        if (audio_title_phase == 1) {
            const int offset = (int)(elapsed * TITLE_MARQUEE_PX_PER_SEC / 1000000);
            if (offset < distance) return offset;
            audio_title_phase = 2;
            /* Start the end hold when the end was reached, not when this pass
               noticed: a 1 ms pass can only overshoot by one pixel. */
            audio_title_phase_us += (int64_t)distance * 1000000 / TITLE_MARQUEE_PX_PER_SEC;
            continue;
        }
        if (elapsed < TITLE_MARQUEE_HOLD_US) return distance;
        audio_title_phase = 0;
        audio_title_phase_us += TITLE_MARQUEE_HOLD_US;
    }
}

/* Restart the line at the first character. The -1 sentinel is what makes the next
   pass repaint even when the new offset happens to be 0, which is the case for a
   title that fits: "restart" must not depend on the offset having changed. */
static void audio_title_restart(int64_t now_us)
{
    audio_title_phase = 0;
    audio_title_phase_us = now_us;
    audio_title_published_offset = -1;
}

/* Service the title line every pass: consume a retune the UI asked for, prepare a
   new name, and advance the marquee. Nothing is drawn while the Audio page is off
   screen (the dirty flag stays set for the repaint when it opens), and nothing is
   drawn when neither the name, the box nor the offset changed, so a title that
   fits is painted once and then left alone. */
static void tick_audio_title(void)
{
    if (!__atomic_load_n(&audio_visible, __ATOMIC_ACQUIRE)) {
        audio_title_seen = false;
        return;
    }
    const int64_t now = esp_timer_get_time();
    /* Every reason the flag is raised -- a new track, a new box, the page opening
       -- restarts the line, so the first character is always readable before it
       moves. An exchange rather than a load keeps a retune landing right here from
       being lost. */
    if (__atomic_exchange_n(&audio_title_dirty, 0, __ATOMIC_ACQ_REL)) audio_title_restart(now);
    if (!audio_title_seen) {
        /* Page just opened: re-read the box as well, so a rotation while the page
           was elsewhere takes effect on this frame. */
        audio_title_seen = true;
        audio_title_view_w = 0;
        audio_title_restart(now);
    }
    const char *title = "No music";
    if (!sd_ready) title = "No SD card";
    else if (counts[KIND_AUDIO] > 0) title = base_name(list_of(KIND_AUDIO)[audio_index].path);
    if (audio_title_ensure(title)) {
        audio_title_view_w = 0;
        audio_title_restart(now);
    }
    const int width = audio_title_box();
    if (width != audio_title_view_w) {
        audio_title_view_w = width;
        audio_title_restart(now);
    }
    if (!audio_title_line) return;
    const int distance = audio_title_natural_w > audio_title_view_w ? audio_title_natural_w - audio_title_view_w : 0;
    const int offset = title_marquee_offset(now, distance);
    if (offset != audio_title_published_offset) {
        audio_title_published_offset = offset;
        audio_title_paint(audio_title_view_w, offset);
    }
}

/* Publish the decoder's progress for the UI task. Only the media task may read
   the audio handle, and the snapshot is also refreshed after every command and
   at the end of every pass so a track change shows its duration immediately. */
static void publish_audio_progress(void)
{
    int position = audio ? audio_file_position_ms(audio) : 0;
    int duration = audio ? audio_file_duration_ms(audio) : 0;
    __atomic_store_n(&audio_position_ms_snapshot, position, __ATOMIC_RELEASE);
    __atomic_store_n(&audio_duration_ms_snapshot, duration, __ATOMIC_RELEASE);
}

static void close_audio(void)
{
    audio_file_close(audio);
    audio = NULL;
    __atomic_store_n(&audio_position_ms_snapshot, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&audio_duration_ms_snapshot, 0, __ATOMIC_RELEASE);
}

/* audio_state is what the UI shows, and it also keys the speaker off: pausing must
   stop feeding the DAC promptly while the PCM already buffered stays put, so that
   resuming continues exactly where it stopped instead of replaying or skipping. */
static void set_audio_state(int state)
{
    __atomic_store_n(&audio_state, state, __ATOMIC_RELEASE);
    audio_hw_set_active(state == 1);
}

/* `flush` says whether the audio already buffered belongs to a stream the user is
   done with (it does for a track they picked: waiting out the ring would be heard as
   the old song playing on) or to the tail of the track that just ended (it does not:
   cutting it off would shorten the song and leave a gap). */
static bool open_audio_index(int index, bool flush)
{
    close_audio();
    /* Armed, not done: the buffered PCM keeps playing while the new file is opened and
       its first frame decoded, which is exactly where a busy card stalls the producer. */
    if (flush) audio_flush_pending = true;
    audio_hw_reset_stream();
    if (!sd_ready || counts[KIND_AUDIO] <= 0 || !codec_ready) return false;
    if (index < 0) index = counts[KIND_AUDIO] - 1;
    if (index >= counts[KIND_AUDIO]) index = 0;
    __atomic_store_n(&audio_index, index, __ATOMIC_RELEASE);
    audio = audio_file_open(list_of(KIND_AUDIO)[audio_index].path);
    /* The title is rendered by tick_audio_title() on the NEXT pass, not here: this
       function runs on the same task that feeds the speaker, so every millisecond spent
       drawing the name before the first PCM is pulled is a millisecond the output task
       has to cover from what is already buffered. Rendering it after that slice has been
       handed over costs nothing audible. */
    __atomic_store_n(&audio_title_dirty, 1, __ATOMIC_RELEASE);
    /* Both outcomes matter: success publishes the fresh duration, failure zeroes
       the progress that belonged to the track just closed. */
    publish_audio_progress();
    if (!audio) {
        snprintf(audio_detail, sizeof(audio_detail), "Cannot open");
        return false;
    }
    return true;
}

static void audio_slice(void)
{
    if (audio_state != 1) return;
    if (!audio && !open_audio_index(audio_index, true)) {
        set_audio_state(0);
        return;
    }
    static int16_t pcm[1152 * 2];
    int channels = 0, hz = 0;
    int frames = audio_file_pull(audio, pcm, 1152, &channels, &hz);
    if (frames > 0 && channels > 0 && hz > 0) {
        /* A jump drops the old track here, with its replacement already in hand, so the
           switch costs the DMA ring's ~93 ms of headroom instead of the SD time the open
           and the first decode just took. */
        if (audio_flush_pending) {
            audio_flush_pending = false;
            audio_hw_flush_output();
        }
        audio_hw_write(pcm, frames, channels, hz);
        snprintf(audio_detail, sizeof(audio_detail), "Playing %d/%d", audio_index + 1, counts[KIND_AUDIO]);
        return;
    }
    if (frames == 0) {
        if (!audio_file_finished(audio)) {
            /* The decoder stopped before the end of the file. Advancing here would
               silently walk through the playlist, so report and stop instead. */
            snprintf(audio_detail, sizeof(audio_detail), "Cannot decode %d/%d", audio_index + 1, counts[KIND_AUDIO]);
            ESP_LOGW(TAG, "audio %d/%d stalled (%s)", audio_index + 1, counts[KIND_AUDIO],
                     list_of(KIND_AUDIO)[audio_index].path);
            set_audio_state(0);
            return;
        }
        /* Natural end of a track: the next one is appended behind the audio still
           queued for this one, so the playlist is seamless and no output is dropped. */
        int next = counts[KIND_AUDIO] ? (audio_index + 1) % counts[KIND_AUDIO] : 0;
        if (!open_audio_index(next, false)) set_audio_state(0);
    }
}

bool media_should_yield(void)
{
    int view = __atomic_load_n(&cmd_view, __ATOMIC_ACQUIRE);
    /* A step to the picture the prefetch is already decoding is not a reason to
       abandon it: the remaining work is less than a fresh decode of the same
       file, and the press is served from the prefetch the moment it lands. */
    if ((view == 1 || view == 2) && prefetch_running && prefetch_target >= 0) {
        int count = counts[KIND_PICTURE];
        if (count > 1 && mode == MEDIA_VIEW_PICTURE) {
            int want = view == 1 ? (indexes[KIND_PICTURE] + 1) % count
                                 : (indexes[KIND_PICTURE] + count - 1) % count;
            if (want == prefetch_target) {
                view = 0;
                prefetch_serving_cmd = true;
            }
        }
    }
    /* view_halt is in here so a decode that is already running when the user
       leaves the Gallery stops then, instead of holding the media task (and the
       prefetch behind it) for the rest of its multi-second run. */
    return __atomic_load_n(&cmd_audio, __ATOMIC_ACQUIRE) != 0 || view != 0 ||
           __atomic_load_n(&video_stop, __ATOMIC_ACQUIRE) != 0 || __atomic_load_n(&view_halt, __ATOMIC_ACQUIRE) != 0;
}

/* video_stop is both "stop the running video" and, through media_should_yield(),
   "abort the decode in progress" -- so setting it with nothing playing would abort
   every later decode. The media loop already clears it on the non-video path; this
   keeps a request from being raised at all in the window before that clear. */
static void request_video_stop(void)
{
    if (__atomic_load_n(&video_active, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&video_stop, 1, __ATOMIC_RELEASE);
    }
}

void media_idle_slice(void)
{
    if (__atomic_load_n(&video_active, __ATOMIC_ACQUIRE)) {
        vTaskDelay(1);
        return;
    }
    if (audio_state == 1) {
        audio_slice();
        return;
    }
    /* Nothing to feed, so the only reason to sleep is to let the idle task run
       its watchdog. At one tick per call that cost half the wall time of a long
       picture decode (a 10 ms sleep every 20 ms). The interval only has to stay
       well inside the 5 s task watchdog, so a picture that takes seconds to
       decode spends ~2% of the wall time in that sleep instead of ~10%; the
       decoders still poll media_should_yield() far more often than this, which
       is what keeps a button press responsive. */
    static int64_t last_yield_us;
    int64_t now = esp_timer_get_time();
    if (now - last_yield_us < 500000) return;
    last_yield_us = now;
    vTaskDelay(1);
}

static void take_audio_cmd(void)
{
    int cmd = __atomic_exchange_n(&cmd_audio, 0, __ATOMIC_ACQ_REL);
    if (cmd == 0) return;
    if (!sd_ready) {
        /* Consumed and refused: leaving the slot set for the card that shows up
           later would replay the command against a catalog the user never saw. */
        snprintf(audio_detail, sizeof(audio_detail), "No SD card");
        return;
    }
    if (!codec_ready) {
        snprintf(audio_detail, sizeof(audio_detail), "Speaker offline");
        return;
    }
    if (counts[KIND_AUDIO] <= 0) {
        snprintf(audio_detail, sizeof(audio_detail), "No music");
        return;
    }
    if (cmd == 2 || cmd == 3) {
        int delta = cmd == 2 ? 1 : counts[KIND_AUDIO] - 1;
        bool was_playing = audio_state == 1;
        /* The user asked for this track: drop what is queued for the old one instead
           of playing it on for another ring's worth. */
        open_audio_index((audio_index + delta) % counts[KIND_AUDIO], true);
        set_audio_state(was_playing && audio ? 1 : 0);
        if (!was_playing) snprintf(audio_detail, sizeof(audio_detail), "Ready %d/%d", audio_index + 1, counts[KIND_AUDIO]);
        return;
    }
    if (audio_state == 1) {
        set_audio_state(2);
        snprintf(audio_detail, sizeof(audio_detail), "Paused %d/%d", audio_index + 1, counts[KIND_AUDIO]);
    } else if (audio) {
        set_audio_state(1);
    } else if (open_audio_index(audio_index, true)) {
        set_audio_state(1);
    }
}

static int view_kind(void)
{
    if (mode == MEDIA_VIEW_VIDEO) return KIND_VIDEO;
    if (mode == MEDIA_VIEW_TEXT) return KIND_TEXT;
    return KIND_PICTURE;
}

/* Consumes a pending view command and reports whether it already drew the
   gallery title for this pass (only the video case at the bottom does). */
static bool take_view_cmd(void)
{
    int cmd = __atomic_exchange_n(&cmd_view, 0, __ATOMIC_ACQ_REL);
    if (cmd == 0) return false;
    int kind = view_kind();
    /* Consumed even without a card. Mode and page are pure state the UI shows,
       but anything that needs the catalog or a file is skipped, and want_video
       only ever goes high when the card, the mode and a video file allow it. */
    if (cmd == 1 || cmd == 2) {
        if (sd_ready && counts[kind] > 0) {
            int delta = cmd == 1 ? 1 : counts[kind] - 1;
            indexes[kind] = (indexes[kind] + delta) % counts[kind];
        }
        text_page = 0;
        decoded_serial = -1;
        if (mode == MEDIA_VIEW_VIDEO) want_video = sd_ready && counts[KIND_VIDEO] > 0;
    } else if (cmd == 3) {
        mode = (mode + 1) % 3;
        text_page = 0;
        decoded_serial = -1;
        want_video = sd_ready && mode == MEDIA_VIEW_VIDEO && counts[KIND_VIDEO] > 0;
    } else if (cmd == 4 || cmd == 5) {
        text_page += cmd == 4 ? 1 : -1;
        decoded_serial = -1;
    } else if (cmd == 6 && mode == MEDIA_VIEW_VIDEO) {
        want_video = sd_ready && counts[KIND_VIDEO] > 0;
        __atomic_store_n(&video_pause, 0, __ATOMIC_RELEASE);
    }
    /* A command changes the file name the title bar shows. While a video is
       playing, show_view() returns at its first line, so it will never draw the
       new name: draw it here. With no video running the loop above decides who
       draws it. Drawing it here as well would flip both title buffers in one
       pass, and the second draw would land in the one the panel is still
       fetching. */
    if (!__atomic_load_n(&video_active, __ATOMIC_ACQUIRE)) return false;
    publish_view_title();
    return true;
}

/* The UI reports the frame it is scanning out. Overwriting that buffer would
   tear the picture, so wait for the UI to rebind (every 200 ms) or leave the
   page. A pending command aborts the wait; past one second the frame is written
   anyway, so the media task can never be parked by a stale bound id. */
static bool wait_frame_buffer(int back)
{
    int serial = __atomic_load_n(&frame_buf_id[back], __ATOMIC_ACQUIRE);
    if (serial < 0) return true;
    int64_t started = esp_timer_get_time();
    static int64_t last_warn = -10000000;
    while (serial == __atomic_load_n(&ui_bound_frame, __ATOMIC_ACQUIRE)) {
        if (media_should_yield()) return false;
        int64_t now = esp_timer_get_time();
        if (now - started > 1000000) {
            if (now - last_warn > 1000000) {
                last_warn = now;
                ESP_LOGW(TAG, "frame %d still displayed after 1 s, overwriting", serial);
            }
            return true;
        }
        vTaskDelay(1);
    }
    return true;
}

/* What each frame buffer holds, plus one decoded frame fetched ahead. A
   1672x941 PNG costs ~8.5 s to decode on this chip, so a picture the user has
   already seen must not be decoded twice: stepping to the next one publishes
   what the media task fetched while the user was looking at this one, and
   stepping back publishes the buffer the previous picture is still sitting in.
   Only the media task touches these. */
typedef struct {
    int mode; /* -1 when the buffer holds nothing that can be republished */
    int index;
    int box_w;
    int box_h;
    int w, h;
    char info[48];
} frame_content_t;

static frame_content_t frame_content[2] = {{.mode = -1}, {.mode = -1}};

/* A video writes both frame buffers straight through video_target_t, and a new
   card means different files, so anything remembered about them is stale. */
static void forget_frames(void)
{
    frame_content[0].mode = -1;
    frame_content[1].mode = -1;
    prefetch_index = -1;
    prefetch_failed_index = -1;
}

static void publish_frame(int back, int out_w, int out_h)
{
    portENTER_CRITICAL(&frame_mux);
    __atomic_store_n(&frame_w, out_w, __ATOMIC_RELEASE);
    __atomic_store_n(&frame_h, out_h, __ATOMIC_RELEASE);
    __atomic_store_n(&frame_front, back, __ATOMIC_RELEASE);
    int id = __atomic_add_fetch(&frame_id, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&frame_buf_id[back], id, __ATOMIC_RELEASE);
    portEXIT_CRITICAL(&frame_mux);
}

static void show_view(void)
{
    if (!__atomic_load_n(&view_armed, __ATOMIC_ACQUIRE) || __atomic_load_n(&video_active, __ATOMIC_ACQUIRE)) return;
    int serial = __atomic_load_n(&box_serial, __ATOMIC_ACQUIRE);
    if (serial == decoded_serial) return;
    int width = __atomic_load_n(&box_w, __ATOMIC_ACQUIRE);
    int height = __atomic_load_n(&box_h, __ATOMIC_ACQUIRE);
    int front = __atomic_load_n(&frame_front, __ATOMIC_ACQUIRE);
    int back = 1 - front;
    publish_view_title();
    if (!sd_ready) {
        snprintf(view_detail, sizeof(view_detail), "No SD card");
        decoded_serial = serial;
        return;
    }
    int kind = view_kind();
    if (counts[kind] <= 0) {
        snprintf(view_detail, sizeof(view_detail), mode == MEDIA_VIEW_VIDEO ? "No videos" :
                                                    mode == MEDIA_VIEW_TEXT ? "No text" : "No pictures");
        decoded_serial = serial;
        return;
    }
    if (mode == MEDIA_VIEW_VIDEO) {
        /* Playback writes its own progress; sitting in the mode without one must
           not leave the previous picture or text detail on screen. */
        snprintf(view_detail, sizeof(view_detail), "%d/%d Video", indexes[KIND_VIDEO] + 1, counts[KIND_VIDEO]);
        decoded_serial = serial;
        return;
    }
    const char *path = list_of(kind)[indexes[kind]].path;
    int out_w = 0, out_h = 0;
    char info[48] = {0};

    /* This picture may still be in the buffer the panel is not showing, or the
       media task may have fetched it while the user was looking at the previous
       one. Both cases are a rebind, not a decode. */
    frame_content_t *current = &frame_content[front];
    if (mode == MEDIA_VIEW_PICTURE && current->mode == mode && current->index == indexes[kind] &&
        current->box_w == width && current->box_h == height) {
        /* Re-entering the Gallery needs no new pixels or buffer publication. */
        snprintf(view_detail, sizeof(view_detail), "%d/%d %s", indexes[kind] + 1, counts[kind], current->info);
        decoded_serial = serial;
        ESP_LOGI(TAG, "view %d/%d from the current frame buffer", indexes[kind] + 1, counts[kind]);
        return;
    }
    frame_content_t *cached = &frame_content[front == 0 ? 1 : 0];
    if (cached->mode == mode && cached->index == indexes[kind] && cached->box_w == width && cached->box_h == height) {
        /* Nothing to write: the panel is showing the other buffer, and this one
           already holds exactly this picture. */
        snprintf(view_detail, sizeof(view_detail), "%d/%d %s", indexes[kind] + 1, counts[kind], cached->info);
        publish_frame(front == 0 ? 1 : 0, cached->w, cached->h);
        decoded_serial = serial;
        ESP_LOGI(TAG, "view %d/%d from the other frame buffer", indexes[kind] + 1, counts[kind]);
        return;
    }
    const bool prefetched = mode == MEDIA_VIEW_PICTURE && prefetch_index == indexes[kind] &&
                            prefetch_box_w == width && prefetch_box_h == height;
    /* Do not decode over the buffer the UI still shows; a command that arrives
       while waiting aborts this pass and the next one retries. */
    if (!wait_frame_buffer(back)) return;
    /* A failed or interrupted decode can still overwrite pixels. The previous
       cache entry stops being valid before the first write, not after success. */
    frame_content[back].mode = -1;
    bool ok = false;
    if (prefetched) {
        memcpy(frames[back], prefetch_buf, (size_t)prefetch_w * prefetch_h * sizeof(uint16_t));
        out_w = prefetch_w;
        out_h = prefetch_h;
        snprintf(info, sizeof(info), "%s", prefetch_info);
        prefetch_index = -1; /* consumed */
        ok = true;
        ESP_LOGI(TAG, "view %d/%d from the prefetch", indexes[kind] + 1, counts[kind]);
    } else if (mode == MEDIA_VIEW_PICTURE) {
        __atomic_store_n(&decode_progress, 0, __ATOMIC_RELEASE);
        ok = image_decode_file(path, frames[back], width, height, &out_w, &out_h, info, sizeof(info));
        __atomic_store_n(&decode_progress, -1, __ATOMIC_RELEASE);
    } else if (mode == MEDIA_VIEW_TEXT) {
        int pages = 1;
        ok = text_render_file(path, text_page, frames[back], width, height, &pages, info, sizeof(info));
        text_pages = pages;
        out_w = width;
        out_h = height;
        if (text_page >= text_pages) text_page = text_pages - 1;
        if (text_page < 0) text_page = 0;
    }
    if (media_should_yield()) return;
    if (!ok) {
        snprintf(view_detail, sizeof(view_detail), "%s", info[0] ? info : "Cannot decode");
        decoded_serial = serial;
        return;
    }
    snprintf(view_detail, sizeof(view_detail), "%d/%d %s", indexes[kind] + 1, counts[kind], info);
    frame_content_t *now = &frame_content[back];
    now->mode = mode;
    now->index = indexes[kind];
    now->box_w = width;
    now->box_h = height;
    now->w = out_w;
    now->h = out_h;
    snprintf(now->info, sizeof(now->info), "%s", info);
    publish_frame(back, out_w, out_h);
    decoded_serial = serial;
}

/* Fetch the picture after the one on screen while the user looks at this one.
   One decode of a camera-sized PNG is several seconds here, so doing it after
   the Next press is what made browsing feel broken. Gated on nothing else
   needing the CPU, and every decoder polls media_should_yield(), so a command
   abandons it immediately and the foreground decode runs instead. */
static void prefetch_next_picture(void)
{
    if (!__atomic_load_n(&view_armed, __ATOMIC_ACQUIRE) || mode != MEDIA_VIEW_PICTURE) return;
    if (!prefetch_buf || !sd_ready || counts[KIND_PICTURE] < 2) return;
    if (__atomic_load_n(&video_active, __ATOMIC_ACQUIRE) || audio_state == 1) return;
    int width = __atomic_load_n(&box_w, __ATOMIC_ACQUIRE);
    int height = __atomic_load_n(&box_h, __ATOMIC_ACQUIRE);
    if (prefetch_box_w != width || prefetch_box_h != height) {
        prefetch_index = -1;
        prefetch_failed_index = -1;
        prefetch_box_w = width;
        prefetch_box_h = height;
    }
    int next = (indexes[KIND_PICTURE] + 1) % counts[KIND_PICTURE];
    if (prefetch_index == next) return; /* already in hand */
    if (prefetch_failed_index == next) return; /* explicit navigation can still retry */
    for (int i = 0; i < 2; ++i) {
        const frame_content_t *cached = &frame_content[i];
        if (cached->mode == MEDIA_VIEW_PICTURE && cached->index == next &&
            cached->box_w == width && cached->box_h == height) return;
    }
    int out_w = 0, out_h = 0;
    char info[48] = {0};
    prefetch_target = next;
    prefetch_running = true;
    prefetch_serving_cmd = false;
    /* Failed/cancelled decodes can overwrite this buffer too. Retire its old
       cache key before the first write so partial pixels are never reused. */
    prefetch_index = -1;
    int64_t started = esp_timer_get_time();
    bool ok = image_decode_file(list_of(KIND_PICTURE)[next].path, prefetch_buf, width, height, &out_w, &out_h, info,
                                sizeof(info));
    prefetch_running = false;
    prefetch_target = -1;
    int elapsed_ms = (int)((esp_timer_get_time() - started) / 1000);
    if (!ok) {
        if (!media_should_yield()) prefetch_failed_index = next;
        /* Interrupted by a command the prefetch was not going to satisfy, or a
           file that will not decode: either way the next press pays for it, so
           say which one it was. */
        ESP_LOGI(TAG, "prefetch %d/%d abandoned after %d ms (%s)", next + 1, counts[KIND_PICTURE], elapsed_ms, info);
        prefetch_serving_cmd = false;
        return;
    }
    prefetch_w = out_w;
    prefetch_h = out_h;
    snprintf(prefetch_info, sizeof(prefetch_info), "%s", info);
    prefetch_index = next;
    ESP_LOGI(TAG, "prefetch %d/%d ready in %d ms%s", next + 1, counts[KIND_PICTURE], elapsed_ms,
             prefetch_serving_cmd ? " (serving a pending step)" : "");
}

static void mount_card(void)
{
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    /* 20 MHz, not 40: this card answers a CRC error to the CSD read at 40 MHz
       (sdmmc_enable_hs_mode_and_check: send_csd 0x108), i.e. it will not mount. */
    host.max_freq_khz = 20000;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = GPIO_NUM_18;
    slot.host_id = SPI2_HOST;
    esp_vfs_fat_mount_config_t config = {
        .format_if_mount_failed = false,
        .max_files = 6,
        .allocation_unit_size = 16 * 1024,
    };
    esp_err_t err = esp_vfs_fat_sdspi_mount("/sdcard", &host, &slot, &config, &card);
    if (err != ESP_OK) {
        __atomic_store_n(&sd_ready, false, __ATOMIC_RELEASE);
        snprintf(audio_detail, sizeof(audio_detail), "No SD card");
        snprintf(view_detail, sizeof(view_detail), "No SD card");
        int64_t now = esp_timer_get_time();
        /* Negative start so a cold-boot failure is logged at once instead of
           being swallowed by the 5 s rate limit. */
        static int64_t last_log = -10000000;
        if (now - last_log > 5000000) {
            last_log = now;
            ESP_LOGW(TAG, "SD mount failed: %s", esp_err_to_name(err));
        }
        return;
    }
    __atomic_store_n(&sd_ready, true, __ATOMIC_RELEASE);
    /* Camera captures land in DCIM; create it on first mount so media_capture_save
       and the Gallery scan both see a real directory (EEXIST is fine). */
    if (mkdir("/sdcard/DCIM", 0775) != 0 && errno != EEXIST) {
        ESP_LOGW(TAG, "mkdir /sdcard/DCIM failed: errno=%d", errno);
    }
    scan_card();
    /* A different card means different files: drop any decoded picture that is
       still sitting in a frame buffer or in the prefetch slot. */
    forget_frames();
    publish_audio_title();
    /* No publish_view_title() here: this pass continues into show_view(), which
       draws the gallery bar itself (decoded_serial is -1 again below). Drawing it
       in both places flipped the two title buffers in the same pass and the
       second draw landed in the buffer the panel was still fetching. The loop
       covers the case where show_view() will not run at all. */
    if (counts[KIND_AUDIO] > 0) snprintf(audio_detail, sizeof(audio_detail), "Ready %d/%d", audio_index + 1, counts[KIND_AUDIO]);
    else snprintf(audio_detail, sizeof(audio_detail), "No music");
    decoded_serial = -1;
    ESP_LOGI(TAG, "SD card mounted");
}


void media_camera_control_init(void);
void media_camera_control_poll(bool sd_ready);

void media_capture_catalog_changed(const char *path)
{
    /* Append on the owning task: existing catalog indices remain valid. */
    const char *name = strrchr(path, '/');
    if (name) add_file(KIND_PICTURE, "/sdcard/DCIM", name + 1);
    forget_frames();
    decoded_serial = -1;
}

static void media_task(void *arg)
{
    media_start_t *start = arg;
    codec_ready = audio_hw_init(start->bus, start->aw);
    /* Bounded retry state: a codec that failed once at boot used to stay offline
       for the whole session. At most three attempts (this one included), one per
       two seconds, so a dead codec never keeps the loop from running. */
    int codec_tries = 1;
    int64_t codec_last_try = esp_timer_get_time();
    if (codec_ready) audio_hw_set_volume(volume_percent);
    else snprintf(audio_detail, sizeof(audio_detail), "Speaker offline");
    while (true) {
        media_camera_control_poll(sd_ready);
        /* Kept above the SD branch: a width retune must still take effect while
           the card is missing, which is when the title is on screen most. */
        tick_audio_title();
        /* Leaving the Gallery raises view_halt instead of writing shared state
           from the UI task; consume it before anything below can act, so a
           command that arrived just before the page was left cannot start a
           video off screen. */
        if (__atomic_exchange_n(&view_halt, 0, __ATOMIC_ACQ_REL)) {
            __atomic_store_n(&want_video, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&view_armed, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&cmd_view, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&video_pause, 0, __ATOMIC_RELEASE);
        }
        /* The volume slider only records its target from the UI task: applying
           it here keeps the I2C write on the task that owns the codec. */
        if (__atomic_exchange_n(&volume_dirty, 0, __ATOMIC_ACQ_REL)) audio_hw_set_volume(volume_percent);
        /* Retry a failed codec bring-up before commands are consumed, so a play
           request landing in the retry pass already sees a live speaker. */
        if (!codec_ready && codec_tries < 3 && esp_timer_get_time() - codec_last_try >= 2000000) {
            codec_last_try = esp_timer_get_time();
            ++codec_tries;
            codec_ready = audio_hw_init(start->bus, start->aw);
            if (codec_ready) {
                audio_hw_set_volume(volume_percent);
                if (sd_ready && counts[KIND_AUDIO] > 0) {
                    snprintf(audio_detail, sizeof(audio_detail), "Ready %d/%d", audio_index + 1, counts[KIND_AUDIO]);
                } else {
                    snprintf(audio_detail, sizeof(audio_detail), "No music");
                }
                ESP_LOGI(TAG, "Speaker ready after retry %d/3", codec_tries);
            }
        }
        /* Commands are consumed every round, card or not: a slot left set would
           replay a stale request against the card that eventually shows up. */
        take_audio_cmd();
        bool title_drawn = take_view_cmd();
        publish_audio_progress();
        /* One gallery-title draw per pass at most. show_view() draws the bar
           itself when it is going to decode or rebind this pass, and the test
           below is exactly its early return, so a pass that will draw there drops
           the pending width request instead of drawing the bar twice: the second
           draw would flip into the buffer the panel is still fetching. The
           exchange sits above the SD branch because a retune (a rotation, or
           entering the page) must take effect while the card is missing, and that
           branch leaves the pass through `continue` before show_view() can run,
           so it draws the pending request itself.
           A request that lands after take_view_cmd() has already drawn the bar is
           dropped with the flag: that draw read the latest view_title_w, so
           nothing is lost. */
        const bool show_owns_title = __atomic_load_n(&view_armed, __ATOMIC_ACQUIRE) &&
                                     !__atomic_load_n(&video_active, __ATOMIC_ACQUIRE) &&
                                     __atomic_load_n(&box_serial, __ATOMIC_ACQUIRE) != decoded_serial;
        bool title_pending = __atomic_exchange_n(&view_title_dirty, 0, __ATOMIC_ACQ_REL) != 0;
        if (title_pending && !show_owns_title && !title_drawn) {
            publish_view_title();
            title_drawn = true;
            title_pending = false;
        }
        if (!sd_ready) {
            mount_card();
            if (!sd_ready) {
                /* This branch waits 2 s and then continues, so show_view() never
                   runs on this pass: a retune that arrived while the card is
                   missing -- a rotation, or entering the page -- has to be drawn
                   here or the bar keeps the previous width until a card appears. */
                if (title_pending && !title_drawn) {
                    publish_view_title();
                    title_drawn = true;
                }
                vTaskDelay(pdMS_TO_TICKS(2000));
                continue;
            }
            /* The card just mounted and decoded_serial is -1 again, so show_view()
               draws the bar on this same pass; publishing here as well would flip
               both title buffers at once. Only cover the passes where show_view()
               returns at its first line. */
            if (title_pending && !title_drawn &&
                !(__atomic_load_n(&view_armed, __ATOMIC_ACQUIRE) && !__atomic_load_n(&video_active, __ATOMIC_ACQUIRE))) {
                publish_view_title();
                title_drawn = true;
            }
        }
        if (__atomic_load_n(&view_armed, __ATOMIC_ACQUIRE) && want_video && mode == MEDIA_VIEW_VIDEO &&
            counts[KIND_VIDEO] > 0 && frames[0] && frames[1]) {
            /* This pass leaves the loop here, so show_view() never runs and the
               bar would keep the previous file name for the whole video. It was
               the unconditional publish at the end of take_view_cmd() that used
               to cover this path. */
            if (!title_drawn) {
                publish_view_title();
                title_drawn = true;
            }
            if (audio_state == 1) set_audio_state(2);
            __atomic_store_n(&video_stop, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&video_active, 1, __ATOMIC_RELEASE);
            /* video_active is up before the slots are cleared, so a command the
               UI sends from now on is turned into a stop request by
               request_video_stop(); one that arrived in the start window on the
               old path stayed in its slot and aborted the first frame as
               "Cannot decode video". */
            __atomic_store_n(&cmd_audio, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&cmd_view, 0, __ATOMIC_RELEASE);
            want_video = false;
            video_target_t target = {
                .bufs = {frames[0], frames[1]},
                .front = &frame_front,
                .publish = publish_frame,
                .bound = &ui_bound_frame,
                .buf_serial = frame_buf_id,
                .box_w = &box_w,
                .box_h = &box_h,
                .stop = &video_stop,
                .pause = &video_pause,
                .info = view_detail,
                .info_len = sizeof(view_detail),
            };
            /* Playback writes both frame buffers directly, so nothing that was
               remembered about their contents survives it. */
            forget_frames();
            video_play_file(list_of(KIND_VIDEO)[indexes[KIND_VIDEO]].path, &target);
            __atomic_store_n(&video_active, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&video_pause, 0, __ATOMIC_RELEASE);
            continue;
        }
        want_video = false;
        /* No video is playing on this path, so a stop request has nothing left to
           stop. video_stop doubles as the "abort the decode in progress" signal for
           picture.c and show_view(), so leaving it set would abort every later
           decode and freeze the Gallery for good. */
        __atomic_store_n(&video_stop, 0, __ATOMIC_RELEASE);
        if (audio_state == 1) audio_slice();
        show_view();
        prefetch_next_picture();
        vTaskDelay(pdMS_TO_TICKS(audio_state == 1 ? 1 : 20));
    }
}

/* Free every buffer media_start() may have partially allocated. Safe on NULL. */
static void media_start_free_buffers(void)
{
    heap_caps_free(catalog);
    catalog = NULL;
    heap_caps_free(frames[0]);
    frames[0] = NULL;
    heap_caps_free(frames[1]);
    frames[1] = NULL;
    heap_caps_free(audio_title[0]);
    audio_title[0] = NULL;
    heap_caps_free(audio_title[1]);
    audio_title[1] = NULL;
    heap_caps_free(view_title[0]);
    view_title[0] = NULL;
    heap_caps_free(view_title[1]);
    view_title[1] = NULL;
    heap_caps_free(prefetch_buf);
    prefetch_buf = NULL;
}

void media_start(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t aw)
{
    media_camera_control_init();
    catalog = heap_caps_calloc(4 * MEDIA_MAX_ITEMS, sizeof(item_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    frames[0] = heap_caps_malloc(MEDIA_MAX_W * MEDIA_MAX_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    frames[1] = heap_caps_malloc(MEDIA_MAX_W * MEDIA_MAX_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    /* One viewport per buffer, at the widest box the UI can ask for and the one
       line height the title draws at: a marquee step re-renders inside these, so
       nothing is ever reallocated and the UI is never handed a moving stride. */
    audio_title[0] = heap_caps_malloc((size_t)TITLE_MAX_W * TITLE_MAX_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    audio_title[1] = heap_caps_malloc((size_t)TITLE_MAX_W * TITLE_MAX_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    view_title[0] = heap_caps_malloc((size_t)TITLE_MAX_W * TITLE_VIEW_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    view_title[1] = heap_caps_malloc((size_t)TITLE_MAX_W * TITLE_VIEW_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    /* Third frame for the picture fetched ahead; sized like the other two so any
       box the UI can ask for fits. */
    prefetch_buf = heap_caps_malloc(MEDIA_MAX_W * MEDIA_MAX_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!catalog || !frames[0] || !frames[1] || !prefetch_buf || !audio_title[0] || !audio_title[1] || !view_title[0] ||
        !view_title[1]) {
        ESP_LOGE(TAG, "Media buffers were not allocated");
        /* Leave media_ok clear and publish a detail the UI already surfaces:
           Home's SD card (via media_sd_summary) and Audio/Gallery detail lines.
           Free whatever did allocate so an OOM mid-list does not leak PSRAM. */
        snprintf(audio_detail, sizeof(audio_detail), "Media OOM");
        snprintf(view_detail, sizeof(view_detail), "Media OOM");
        media_start_free_buffers();
        return;
    }
    /* The two title buffers are disjoint, so the panel never fetches one the
       media task is writing. Publish one of them before the task starts. */
    paint_audio_title("No SD card");
    /* Gallery gets the same treatment: draw one buffer, then make it the front,
       so the UI can never bind a title buffer that is still blank. The width the
       draw used is published with the buffer, so the UI binds a matching stride. */
    int view_width = __atomic_load_n(&view_title_w, __ATOMIC_ACQUIRE);
    text_draw_title(view_title[0], view_width, TITLE_VIEW_H, "Gallery");
    __atomic_store_n(&view_title_front_w, view_width, __ATOMIC_RELEASE);
    __atomic_store_n(&view_title_front, 0, __ATOMIC_RELEASE);
    __atomic_fetch_add(&view_title_id, 1, __ATOMIC_RELEASE);
    start_args.bus = bus;
    start_args.aw = aw;
    /* xTaskCreate reports failure; media_start() itself cannot, so a task that
       never ran has to be visible here in the log. */
    BaseType_t started = xTaskCreate(media_task, "media", 32768, &start_args, 4, NULL);
    if (started != pdPASS) {
        ESP_LOGE(TAG, "media task not started");
        snprintf(audio_detail, sizeof(audio_detail), "Media task fail");
        snprintf(view_detail, sizeof(view_detail), "Media task fail");
        media_start_free_buffers();
        return;
    }
    __atomic_store_n(&media_ok, 1, __ATOMIC_RELEASE);
}

bool media_ready(void) { return __atomic_load_n(&media_ok, __ATOMIC_ACQUIRE) != 0; }

bool media_sd_ready(void) { return __atomic_load_n(&sd_ready, __ATOMIC_ACQUIRE); }
bool media_audio_hw_ready(void) { return codec_ready; }

void media_sd_summary(char *buffer, size_t length)
{
    if (!buffer || length == 0) return;
    if (!__atomic_load_n(&media_ok, __ATOMIC_ACQUIRE)) {
        snprintf(buffer, length, "media fail");
        return;
    }
    if (!__atomic_load_n(&sd_ready, __ATOMIC_ACQUIRE)) {
        snprintf(buffer, length, "no card");
        return;
    }
    snprintf(buffer, length, "%da %dp %dv %dt", __atomic_load_n(&counts[KIND_AUDIO], __ATOMIC_ACQUIRE),
             __atomic_load_n(&counts[KIND_PICTURE], __ATOMIC_ACQUIRE), __atomic_load_n(&counts[KIND_VIDEO], __ATOMIC_ACQUIRE),
             __atomic_load_n(&counts[KIND_TEXT], __ATOMIC_ACQUIRE));
}

/* Shared tail of the two title copies below: check the geometry the media task
   published against the caller's buffer and copy the pixels. A caller that gets
   false because the id it read first has moved on retries the whole seqlock;
   every other false is final. */
static bool title_copy_pixels(uint16_t *dst, int dst_cap_w, int dst_cap_h, const uint16_t *src, int width, int height)
{
    if (!dst || !src) return false;
    if (width < 1 || height < 1 || width > dst_cap_w || height > dst_cap_h) return false;
    memcpy(dst, src, (size_t)width * (size_t)height * sizeof(uint16_t));
    return true;
}

void media_audio_info(media_audio_info_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!__atomic_load_n(&media_ok, __ATOMIC_ACQUIRE)) {
        snprintf(out->detail, sizeof(out->detail), "%s",
                 audio_detail[0] ? audio_detail : "Media not ready");
        return;
    }
    out->state = __atomic_load_n(&audio_state, __ATOMIC_ACQUIRE);
    out->index = __atomic_load_n(&audio_index, __ATOMIC_ACQUIRE);
    out->count = __atomic_load_n(&counts[KIND_AUDIO], __ATOMIC_ACQUIRE);
    /* Snapshot only: the media task owns the decoder handle and frees it on the
       next track change, so dereferencing it here would be a use-after-free. */
    out->position_ms = __atomic_load_n(&audio_position_ms_snapshot, __ATOMIC_ACQUIRE);
    out->duration_ms = __atomic_load_n(&audio_duration_ms_snapshot, __ATOMIC_ACQUIRE);
    /* Pixels, box and id are read as one snapshot under title_mux, the same lock
       the media task commits them under, so a marquee repaint cannot make this
       report a buffer with another draw's box. */
    int front = -1;
    portENTER_CRITICAL(&title_mux);
    front = audio_title_front;
    out->title_id = audio_title_id;
    out->title_w = audio_title_front_w;
    out->title_h = audio_title_front_h;
    portEXIT_CRITICAL(&title_mux);
    out->title_pixels = (front == 0 || front == 1) ? audio_title[front] : NULL;
    copy_audio_title_text(out->title, sizeof(out->title));
    snprintf(out->detail, sizeof(out->detail), "%s", audio_detail);
}

bool media_audio_title_copy(uint16_t *dst, int dst_cap_w, int dst_cap_h, int *out_w, int *out_h, int *out_id)
{
    if (!dst || !audio_title[0] || !audio_title[1]) return false;
    /* The media task commits pixels, box and id as one step under title_mux, and
       this copies them under the same lock: a marquee repaint cannot start
       overwriting the buffer between the geometry read and the memcpy, and a copy
       that cannot fit returns false before touching the caller's buffer (which is
       the image LVGL is displaying). Holding the lock across the memcpy is what
       replaces the old "read id, copy, read id again" retry, which could still
       have mutated the destination with a torn frame before noticing. */
    bool ok = false;
    portENTER_CRITICAL(&title_mux);
    const int front = audio_title_front;
    const int width = audio_title_front_w;
    const int height = audio_title_front_h;
    if ((front == 0 || front == 1) && width >= 1 && height >= 1 && width <= dst_cap_w && height <= dst_cap_h) {
        memcpy(dst, audio_title[front], (size_t)width * (size_t)height * sizeof(uint16_t));
        if (out_w) *out_w = width;
        if (out_h) *out_h = height;
        if (out_id) *out_id = audio_title_id;
        ok = true;
    }
    portEXIT_CRITICAL(&title_mux);
    return ok;
}

void media_audio_toggle(void) { __atomic_store_n(&cmd_audio, 1, __ATOMIC_RELEASE); }
void media_audio_next(void) { __atomic_store_n(&cmd_audio, 2, __ATOMIC_RELEASE); }
void media_audio_prev(void) { __atomic_store_n(&cmd_audio, 3, __ATOMIC_RELEASE); }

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
media_view_t media_view_get(void) { return (media_view_t)mode; }

void media_view_info(media_view_info_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!__atomic_load_n(&media_ok, __ATOMIC_ACQUIRE)) {
        out->progress = -1;
        snprintf(out->detail, sizeof(out->detail), "%s",
                 view_detail[0] ? view_detail : "Media not ready");
        return;
    }
    out->mode = (media_view_t)mode;
    int kind = view_kind();
    out->index = indexes[kind];
    out->count = __atomic_load_n(&counts[kind], __ATOMIC_ACQUIRE);
    out->page = text_page;
    out->pages = text_pages;
    out->playing = __atomic_load_n(&video_active, __ATOMIC_ACQUIRE) != 0;
    out->paused = __atomic_load_n(&video_pause, __ATOMIC_ACQUIRE) != 0;
    portENTER_CRITICAL(&frame_mux);
    out->frame_id = __atomic_load_n(&frame_id, __ATOMIC_ACQUIRE);
    int front = __atomic_load_n(&frame_front, __ATOMIC_ACQUIRE);
    out->width = __atomic_load_n(&frame_w, __ATOMIC_ACQUIRE);
    out->height = __atomic_load_n(&frame_h, __ATOMIC_ACQUIRE);
    out->pixels = (front == 0 || front == 1) ? frames[front] : NULL;
    portEXIT_CRITICAL(&frame_mux);
    out->title_id = __atomic_load_n(&view_title_id, __ATOMIC_ACQUIRE);
    int title_front = __atomic_load_n(&view_title_front, __ATOMIC_ACQUIRE);
    out->title_pixels = (title_front == 0 || title_front == 1) ? view_title[title_front] : NULL;
    /* The width the published pixels were drawn with, not the latest request:
       a stride taken from a request that has not been rendered yet shears the
       title until the media task catches up. */
    out->title_w = __atomic_load_n(&view_title_front_w, __ATOMIC_ACQUIRE);
    out->title_h = TITLE_VIEW_H;
    out->progress = __atomic_load_n(&decode_progress, __ATOMIC_ACQUIRE);
    snprintf(out->detail, sizeof(out->detail), "%s", view_detail);
}

bool media_view_title_copy(uint16_t *dst, int dst_cap_w, int dst_cap_h, int *out_w, int *out_h, int *out_id)
{
    if (!view_title[0] || !view_title[1]) return false;
    /* Same seqlock as media_audio_title_copy(). The gallery bar is a single line
       whatever the file name, so its height is the TITLE_VIEW_H every draw used
       instead of a published variable. */
    for (int attempt = 0; attempt < 3; ++attempt) {
        int id = __atomic_load_n(&view_title_id, __ATOMIC_ACQUIRE);
        int front = __atomic_load_n(&view_title_front, __ATOMIC_ACQUIRE);
        int width = __atomic_load_n(&view_title_front_w, __ATOMIC_ACQUIRE);
        if (front != 0 && front != 1) return false;
        if (!title_copy_pixels(dst, dst_cap_w, dst_cap_h, view_title[front], width, TITLE_VIEW_H)) return false;
        if (__atomic_load_n(&view_title_id, __ATOMIC_ACQUIRE) != id) continue;
        if (out_w) *out_w = width;
        if (out_h) *out_h = TITLE_VIEW_H;
        if (out_id) *out_id = id;
        return true;
    }
    return false;
}

void media_view_request(int width, int height)
{
    if (width < 16) width = 16;
    if (height < 16) height = 16;
    if (width > MEDIA_MAX_W) width = MEDIA_MAX_W;
    if (height > MEDIA_MAX_H) height = MEDIA_MAX_H;
    /* Gallery derives its own title width from the picture box rather than
       borrowing title_w, which the Audio page owns. Every request bumps
       box_serial and therefore republishes the title from the media task, which
       is the only writer allowed to touch these buffers. */
    int title_width = width - TITLE_VIEW_INSET;
    if (title_width < TITLE_MIN_W) title_width = TITLE_MIN_W;
    if (title_width > TITLE_MAX_W) title_width = TITLE_MAX_W;
    __atomic_store_n(&view_title_w, title_width, __ATOMIC_RELEASE);
    __atomic_store_n(&box_w, width, __ATOMIC_RELEASE);
    __atomic_store_n(&box_h, height, __ATOMIC_RELEASE);
    /* The new width must reach the pixels even when show_view() will not run
       (no card, video playing), so ask the media task to redraw the title. */
    __atomic_store_n(&view_title_dirty, 1, __ATOMIC_RELEASE);
    /* Entering the page supersedes a halt the media task has not consumed yet:
       a pass stuck in a long decode can consume one after this point, and
       without this the page would be disarmed while it is visibly on screen. */
    __atomic_store_n(&view_halt, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&view_armed, 1, __ATOMIC_RELEASE);
    __atomic_fetch_add(&box_serial, 1, __ATOMIC_RELEASE);
}

void media_view_step(int delta)
{
    __atomic_store_n(&cmd_view, delta >= 0 ? 1 : 2, __ATOMIC_RELEASE);
    request_video_stop();
}

void media_view_cycle(void)
{
    __atomic_store_n(&cmd_view, 3, __ATOMIC_RELEASE);
    request_video_stop();
}

void media_view_page(int delta)
{
    __atomic_store_n(&cmd_view, delta >= 0 ? 4 : 5, __ATOMIC_RELEASE);
}

void media_view_play_toggle(void)
{
    if (__atomic_load_n(&video_active, __ATOMIC_ACQUIRE)) {
        int paused = __atomic_load_n(&video_pause, __ATOMIC_ACQUIRE);
        __atomic_store_n(&video_pause, paused ? 0 : 1, __ATOMIC_RELEASE);
        return;
    }
    __atomic_store_n(&cmd_view, 6, __ATOMIC_RELEASE);
}

void media_view_halt(void)
{
    /* Command-style halt consumed by the media task, which drops any pending
       view command and clears view_armed: writing want_video directly from here
       raced the task and left commands in the slot to start a video off screen. */
    request_video_stop();
    __atomic_store_n(&video_pause, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&view_halt, 1, __ATOMIC_RELEASE);
}

void media_view_bound(int frame_id)
{
    /* Pure release: the media task re-reads this on every wait iteration, so a
       rebind (or -1 from a page teardown) lets a waiting decode proceed. */
    __atomic_store_n(&ui_bound_frame, frame_id, __ATOMIC_RELEASE);
}

/* Called from the decoders in picture.c, which run on the media task. The value
   only ever moves forward inside one decode, and show_view() owns the -1. */
void media_decode_progress(int percent)
{
    /* A prefetch runs while the user is looking at a finished picture, so its
       progress must not take over the status line. The exception is a prefetch
       that is finishing a step the user has already asked for: then the number
       is exactly what they are waiting on. */
    if (prefetch_running && !prefetch_serving_cmd) return;
    if (percent < 0) percent = 0;
    if (percent > 99) percent = 99;
    __atomic_store_n(&decode_progress, percent, __ATOMIC_RELEASE);
}

/* Called from the UI task, concurrently with the media task. It only publishes
   the box and raises a flag: rendering from here would race the media task into
   the same back buffer. The media task picks the change up in tick_audio_title(),
   an exchange rather than a load, so a retune landing right there is not lost.
   The height is normalised to the single line the Audio title draws at, whatever
   the page passes, so a portrait/landscape switch cannot ask for two heights. */
void media_title_area(int width, int height)
{
    if (width < TITLE_MIN_W) width = TITLE_MIN_W;
    if (width > TITLE_MAX_W) width = TITLE_MAX_W;
    if (height < TITLE_MIN_H) height = TITLE_MIN_H;
    if (height > TITLE_MAX_H) height = TITLE_MAX_H;
    if (width == __atomic_load_n(&title_w, __ATOMIC_ACQUIRE) &&
        height == __atomic_load_n(&title_max_h, __ATOMIC_ACQUIRE)) {
        return;
    }
    __atomic_store_n(&title_w, width, __ATOMIC_RELEASE);
    __atomic_store_n(&title_max_h, height, __ATOMIC_RELEASE);
    __atomic_store_n(&audio_title_dirty, 1, __ATOMIC_RELEASE);
}

void media_audio_visible(bool visible)
{
    if (visible) {
        /* Re-arm the repaint as well: the box may not have changed since the last
           visit, and media_title_area() only marks dirty on a change. The media
           task also restarts the line on this transition, so the title is readable
           from the first frame rather than resuming mid-scroll. */
        __atomic_store_n(&audio_visible, 1, __ATOMIC_RELEASE);
        __atomic_store_n(&audio_title_dirty, 1, __ATOMIC_RELEASE);
    } else {
        __atomic_store_n(&audio_visible, 0, __ATOMIC_RELEASE);
    }
}
