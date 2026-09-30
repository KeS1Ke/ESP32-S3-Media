#include "media.h"
#include "media_internal.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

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
/* The track title is drawn statically: text_render_title_block() wraps it and
   picks the largest glyph cell that fits, so nothing is cut off and no scrolling
   (and therefore no tearing) is needed. */
#define TITLE_MAX_W MEDIA_MAX_W
#define TITLE_MAX_H 48
#define TITLE_MIN_W 64
#define TITLE_MIN_H 16
/* The Gallery stays a single 16 px line; only the Audio title wraps. */
#define TITLE_VIEW_H 16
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
/* Title area the Audio page can show. media_title_area() retunes it from the UI
   task, so both are only ever touched atomically. */
static volatile int title_w = 300;
static volatile int title_max_h = 32;
/* Gallery keeps its own title width: title_w is retuned by the Audio page only,
   so reading it here made the Gallery bar depend on whichever page had been
   visited last (300 px on a 240 px portrait screen when entered from the menu).
   288 is the landscape value derived in media_view_request(). */
static volatile int view_title_w = 288;
static int audio_title_h = 16;
static volatile int audio_title_front;
static volatile int view_title_front;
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
/* Which title the buffer currently holds, so repeating the same one on every
   playlist move does not read the fonts (and the SD card) again. */
static char audio_title_source[240] = "\x01";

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
        int kind = classify(entry->d_name);
        if (kind >= 0) add_file(kind, dir, entry->d_name);
    }
    closedir(handle);
}

static void scan_card(void)
{
    /* The Home page reads these from the UI task, so the reset is atomic too. */
    for (int kind = 0; kind < 4; ++kind) __atomic_store_n(&counts[kind], 0, __ATOMIC_RELEASE);
    static const char *dirs[] = {"/sdcard", "/sdcard/MUSIC", "/sdcard/PICTURE", "/sdcard/VIDEO", "/sdcard/TEXT"};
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
       front_w -> front -> id, the same pair-then-tag discipline as the audio
       title: the UI reads id first and this pair last, so a rebind always gets
       pixels and width from the same draw. */
    __atomic_store_n(&view_title_front_w, width, __ATOMIC_RELEASE);
    /* Flip before counting the id up: the UI only rebinds on an id change, so an
       id ahead of a front buffer that has not moved yet would hand it the back
       buffer this task paints into next. */
    __atomic_store_n(&view_title_front, back, __ATOMIC_RELEASE);
    __atomic_fetch_add(&view_title_id, 1, __ATOMIC_RELEASE);
}

/* Render the title into the back buffer and publish it. Only the media task calls
   this, so the title buffers have a single writer. */
static void paint_audio_title(const char *title)
{
    if (!audio_title[0] || !audio_title[1]) return;
    int width = __atomic_load_n(&title_w, __ATOMIC_ACQUIRE);
    int max_h = __atomic_load_n(&title_max_h, __ATOMIC_ACQUIRE);
    if (width < TITLE_MIN_W || width > TITLE_MAX_W) return;
    if (max_h < TITLE_MIN_H || max_h > TITLE_MAX_H) return;
    int back = 1 - __atomic_load_n(&audio_title_front, __ATOMIC_ACQUIRE);
    int used = text_render_title_block(audio_title[back], width, max_h, title);
    if (used < TITLE_MIN_H) used = TITLE_MIN_H;
    audio_title_h = used;
    if (strcmp(title, audio_title_source) != 0) {
        snprintf(audio_title_source, sizeof(audio_title_source), "%s", title);
        ESP_LOGI(TAG, "title \"%s\": %dpx tall in %dx%d box", title, used, width, max_h);
    }
    __atomic_store_n(&audio_title_front, back, __ATOMIC_RELEASE);
    __atomic_fetch_add(&audio_title_id, 1, __ATOMIC_RELEASE);
}

/* Service a title-area retune requested by the UI task. An exchange rather than a
   load keeps a retune landing right here from being lost. */
static void tick_audio_title(void)
{
    if (!__atomic_exchange_n(&audio_title_dirty, 0, __ATOMIC_ACQ_REL)) return;
    const char *title = "No music";
    if (!sd_ready) title = "No SD card";
    else if (counts[KIND_AUDIO] > 0) title = base_name(list_of(KIND_AUDIO)[audio_index].path);
    paint_audio_title(title);
    publish_view_title();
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
    return __atomic_load_n(&cmd_audio, __ATOMIC_ACQUIRE) != 0 || __atomic_load_n(&cmd_view, __ATOMIC_ACQUIRE) != 0 ||
           __atomic_load_n(&video_stop, __ATOMIC_ACQUIRE) != 0;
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
    if (audio_state == 1) audio_slice();
    else vTaskDelay(1);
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

static void take_view_cmd(void)
{
    int cmd = __atomic_exchange_n(&cmd_view, 0, __ATOMIC_ACQ_REL);
    if (cmd == 0) return;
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
    publish_view_title();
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

static void show_view(void)
{
    if (!__atomic_load_n(&view_armed, __ATOMIC_ACQUIRE) || __atomic_load_n(&video_active, __ATOMIC_ACQUIRE)) return;
    int serial = __atomic_load_n(&box_serial, __ATOMIC_ACQUIRE);
    if (serial == decoded_serial) return;
    int width = __atomic_load_n(&box_w, __ATOMIC_ACQUIRE);
    int height = __atomic_load_n(&box_h, __ATOMIC_ACQUIRE);
    int back = 1 - __atomic_load_n(&frame_front, __ATOMIC_ACQUIRE);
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
    /* Do not decode over the buffer the UI still shows; a command that arrives
       while waiting aborts this pass and the next one retries. */
    if (!wait_frame_buffer(back)) return;
    bool ok = false;
    if (mode == MEDIA_VIEW_PICTURE) ok = image_decode_file(path, frames[back], width, height, &out_w, &out_h, info, sizeof(info));
    else if (mode == MEDIA_VIEW_TEXT) {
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
    __atomic_store_n(&frame_w, out_w, __ATOMIC_RELEASE);
    __atomic_store_n(&frame_h, out_h, __ATOMIC_RELEASE);
    __atomic_store_n(&frame_front, back, __ATOMIC_RELEASE);
    /* The id travels with the buffer, in this order: the UI can only bind a
       frame id it read from frame_id, and buf_serial[back] is then already
       up to date before this task can consider the buffer writable again. */
    int id = __atomic_add_fetch(&frame_id, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&frame_buf_id[back], id, __ATOMIC_RELEASE);
    decoded_serial = serial;
}

static void mount_card(void)
{
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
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
    scan_card();
    publish_audio_title();
    publish_view_title();
    if (counts[KIND_AUDIO] > 0) snprintf(audio_detail, sizeof(audio_detail), "Ready %d/%d", audio_index + 1, counts[KIND_AUDIO]);
    else snprintf(audio_detail, sizeof(audio_detail), "No music");
    decoded_serial = -1;
    ESP_LOGI(TAG, "SD card mounted");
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
        /* A box request changes the title width while show_view() may not run at
           all (no card, video playing), so redraw the title from here. It sits
           before the commands because a pending step also republishes; the two
           only overlap when both land in the same pass. */
        if (__atomic_exchange_n(&view_title_dirty, 0, __ATOMIC_ACQ_REL)) publish_view_title();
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
        take_view_cmd();
        publish_audio_progress();
        if (!sd_ready) {
            mount_card();
            if (!sd_ready) {
                vTaskDelay(pdMS_TO_TICKS(2000));
                continue;
            }
        }
        if (__atomic_load_n(&view_armed, __ATOMIC_ACQUIRE) && want_video && mode == MEDIA_VIEW_VIDEO &&
            counts[KIND_VIDEO] > 0 && frames[0] && frames[1]) {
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
                .width = &frame_w,
                .height = &frame_h,
                .frame_id = &frame_id,
                .bound = &ui_bound_frame,
                .buf_serial = frame_buf_id,
                .box_w = &box_w,
                .box_h = &box_h,
                .stop = &video_stop,
                .pause = &video_pause,
                .info = view_detail,
                .info_len = sizeof(view_detail),
            };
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
        vTaskDelay(pdMS_TO_TICKS(audio_state == 1 ? 1 : 20));
    }
}

void media_start(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t aw)
{
    catalog = heap_caps_calloc(4 * MEDIA_MAX_ITEMS, sizeof(item_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    frames[0] = heap_caps_malloc(MEDIA_MAX_W * MEDIA_MAX_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    frames[1] = heap_caps_malloc(MEDIA_MAX_W * MEDIA_MAX_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    /* Sized for the widest and tallest title the UI can ask for, so a retune
       never reallocates and never reflows the pixels the UI is reading. */
    audio_title[0] = heap_caps_malloc((size_t)TITLE_MAX_W * TITLE_MAX_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    audio_title[1] = heap_caps_malloc((size_t)TITLE_MAX_W * TITLE_MAX_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    view_title[0] = heap_caps_malloc((size_t)TITLE_MAX_W * TITLE_VIEW_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    view_title[1] = heap_caps_malloc((size_t)TITLE_MAX_W * TITLE_VIEW_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!catalog || !frames[0] || !frames[1] || !audio_title[0] || !audio_title[1] || !view_title[0] || !view_title[1]) {
        ESP_LOGE(TAG, "Media buffers were not allocated");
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
    if (started != pdPASS) ESP_LOGE(TAG, "media task not started");
}

bool media_sd_ready(void) { return __atomic_load_n(&sd_ready, __ATOMIC_ACQUIRE); }
bool media_audio_hw_ready(void) { return codec_ready; }

void media_sd_summary(char *buffer, size_t length)
{
    if (!buffer || length == 0) return;
    if (!__atomic_load_n(&sd_ready, __ATOMIC_ACQUIRE)) {
        snprintf(buffer, length, "no card");
        return;
    }
    snprintf(buffer, length, "%da %dp %dv %dt", __atomic_load_n(&counts[KIND_AUDIO], __ATOMIC_ACQUIRE),
             __atomic_load_n(&counts[KIND_PICTURE], __ATOMIC_ACQUIRE), __atomic_load_n(&counts[KIND_VIDEO], __ATOMIC_ACQUIRE),
             __atomic_load_n(&counts[KIND_TEXT], __ATOMIC_ACQUIRE));
}

void media_audio_info(media_audio_info_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->state = __atomic_load_n(&audio_state, __ATOMIC_ACQUIRE);
    out->index = __atomic_load_n(&audio_index, __ATOMIC_ACQUIRE);
    out->count = __atomic_load_n(&counts[KIND_AUDIO], __ATOMIC_ACQUIRE);
    /* Snapshot only: the media task owns the decoder handle and frees it on the
       next track change, so dereferencing it here would be a use-after-free. */
    out->position_ms = __atomic_load_n(&audio_position_ms_snapshot, __ATOMIC_ACQUIRE);
    out->duration_ms = __atomic_load_n(&audio_duration_ms_snapshot, __ATOMIC_ACQUIRE);
    out->title_id = __atomic_load_n(&audio_title_id, __ATOMIC_ACQUIRE);
    int front = __atomic_load_n(&audio_title_front, __ATOMIC_ACQUIRE);
    out->title_pixels = (front == 0 || front == 1) ? audio_title[front] : NULL;
    out->title_w = __atomic_load_n(&title_w, __ATOMIC_ACQUIRE);
    out->title_h = audio_title_h;
    snprintf(out->detail, sizeof(out->detail), "%s", audio_detail);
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
    out->mode = (media_view_t)mode;
    int kind = view_kind();
    out->index = indexes[kind];
    out->count = __atomic_load_n(&counts[kind], __ATOMIC_ACQUIRE);
    out->page = text_page;
    out->pages = text_pages;
    out->playing = __atomic_load_n(&video_active, __ATOMIC_ACQUIRE) != 0;
    out->paused = __atomic_load_n(&video_pause, __ATOMIC_ACQUIRE) != 0;
    out->frame_id = __atomic_load_n(&frame_id, __ATOMIC_ACQUIRE);
    int front = __atomic_load_n(&frame_front, __ATOMIC_ACQUIRE);
    out->width = __atomic_load_n(&frame_w, __ATOMIC_ACQUIRE);
    out->height = __atomic_load_n(&frame_h, __ATOMIC_ACQUIRE);
    out->pixels = (front == 0 || front == 1) ? frames[front] : NULL;
    out->title_id = __atomic_load_n(&view_title_id, __ATOMIC_ACQUIRE);
    int title_front = __atomic_load_n(&view_title_front, __ATOMIC_ACQUIRE);
    out->title_pixels = (title_front == 0 || title_front == 1) ? view_title[title_front] : NULL;
    /* The width the published pixels were drawn with, not the latest request:
       a stride taken from a request that has not been rendered yet shears the
       title until the media task catches up. */
    out->title_w = __atomic_load_n(&view_title_front_w, __ATOMIC_ACQUIRE);
    out->title_h = TITLE_VIEW_H;
    snprintf(out->detail, sizeof(out->detail), "%s", view_detail);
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

/* Called from the UI task, concurrently with the media task. It only publishes
   the box and raises a flag: rendering from here would race the media task into
   the same back buffer. The media task picks the change up in tick_audio_title(). */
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
