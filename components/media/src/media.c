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
/* The track title is rendered once into a strip this wide and then scrolled by
   copying windows out of it, so no scroll step ever touches the SD fonts. */
#define TITLE_STRIP_MAX 1024
#define TITLE_MIN_W 64
#define TITLE_MAX_W MEDIA_MAX_W
#define TITLE_SCROLL_GAP 32
#define TITLE_SCROLL_STEP 8
#define TITLE_SCROLL_PERIOD_US 200000
#define KIND_AUDIO 0
#define KIND_PICTURE 1
#define KIND_VIDEO 2
#define KIND_TEXT 3

typedef struct {
    char path[240];
} item_t;

static item_t *catalog;
static int counts[4];
static int indexes[4];
static sdmmc_card_t *card;
static bool sd_ready;
static bool codec_ready;
static volatile int volume_percent = 25;
static int audio_state;
static int audio_index;
static audio_file_t *audio;
static char audio_detail[64] = "No SD card";
static char view_detail[72] = "No SD card";
static uint16_t *frames[2];
/* Two window buffers hold the visible slice of the title: the media task always
   blits into the back one and LVGL reads the front one, which is what keeps a
   scroll step from tearing the image the panel is still fetching. */
static uint16_t *audio_title[2];
static uint16_t *audio_title_strip;
static uint16_t *view_title;
static volatile int frame_front;
static volatile int frame_w;
static volatile int frame_h;
static volatile int frame_id;
/* Published as a pair with audio_title_front: the UI only accepts title_pixels
   when the title id it read alongside it is still current. */
static volatile int audio_title_id;
static volatile int view_title_id;
static volatile int cmd_audio;
static volatile int cmd_view;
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
/* Width the Audio page can show; media_title_area() retunes it from the UI
   task, so title_w and audio_title_front are only ever touched atomically. */
static volatile int title_w = 300;
static int title_h = 16;
static int audio_title_strip_w;
static int audio_title_period;
static int audio_title_offset;
static volatile int audio_title_front;
/* Set by media_title_area() when the UI retunes the width and cleared by the
   media task, so every touch of the window buffers and of audio_title_next_us
   stays on the media task. */
static volatile int audio_title_dirty;
static int64_t audio_title_next_us;
/* Which title the strip currently holds, so repeating the same one on every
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
    if (counts[kind] >= MEDIA_MAX_ITEMS) return;
    item_t *item = &list_of(kind)[counts[kind]];
    int wrote = snprintf(item->path, sizeof(item->path), "%s/%s", dir, name);
    if (wrote > 0 && wrote < (int)sizeof(item->path)) counts[kind]++;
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
    memset(counts, 0, sizeof(counts));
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
    const char *title = "Gallery";
    int kind = mode == MEDIA_VIEW_PICTURE ? KIND_PICTURE : mode == MEDIA_VIEW_VIDEO ? KIND_VIDEO : KIND_TEXT;
    if (!sd_ready) title = "No SD card";
    else if (counts[kind] > 0) title = base_name(list_of(kind)[indexes[kind]].path);
    else if (mode == MEDIA_VIEW_VIDEO) title = "No video";
    else if (mode == MEDIA_VIEW_TEXT) title = "No text";
    text_draw_title(view_title, title_w, title_h, title);
    __atomic_fetch_add(&view_title_id, 1, __ATOMIC_RELEASE);
}

/* Copy the current window out of the strip into the back buffer and publish it.
   Pure memory work: it never reaches for the fonts, so it is safe to run on every
   scroll step. The offset is only normalised into [0, period) here: the blitter
   already wraps with `offset % period` and guards the read with `sx < strip_w`,
   so clamping against the strip capacity on top of that would cut the cycle short
   for titles longer than the capacity. */
static void blit_audio_title_window(void)
{
    if (!audio_title_strip || !audio_title[0] || !audio_title[1]) return;
    int width = __atomic_load_n(&title_w, __ATOMIC_ACQUIRE);
    if (width < TITLE_MIN_W || width > TITLE_MAX_W) return;
    int offset = audio_title_offset;
    if (audio_title_period > 0) offset %= audio_title_period;
    else offset = 0;
    int back = 1 - __atomic_load_n(&audio_title_front, __ATOMIC_ACQUIRE);
    text_blit_title_window(audio_title[back], width, title_h, audio_title_strip, audio_title_strip_w,
                           audio_title_period, offset);
    __atomic_store_n(&audio_title_front, back, __ATOMIC_RELEASE);
    __atomic_fetch_add(&audio_title_id, 1, __ATOMIC_RELEASE);
}

/* Rerender the strip only when the title really changed. Callers reach this on
   every track change, and re-reading the fonts for an unchanged title would put
   an SD access on the path to every scroll start. */
static void paint_audio_title(const char *title)
{
    if (!audio_title_strip || !audio_title[0] || !audio_title[1]) return;
    if (strcmp(title, audio_title_source) != 0) {
        snprintf(audio_title_source, sizeof(audio_title_source), "%s", title);
        audio_title_strip_w = text_render_title_strip(audio_title_strip, TITLE_STRIP_MAX, title_h, title);
        if (audio_title_strip_w < 0) audio_title_strip_w = 0;
        if (audio_title_strip_w > TITLE_STRIP_MAX) audio_title_strip_w = TITLE_STRIP_MAX;
        audio_title_period = audio_title_strip_w + TITLE_SCROLL_GAP;
        audio_title_offset = 0;
        ESP_LOGI(TAG, "title \"%s\": %dpx in %dpx window%s", title, audio_title_strip_w,
                 __atomic_load_n(&title_w, __ATOMIC_ACQUIRE),
                 audio_title_strip_w > __atomic_load_n(&title_w, __ATOMIC_ACQUIRE) ? ", scrolling" : "");
    }
    blit_audio_title_window();
    audio_title_next_us = esp_timer_get_time() + TITLE_SCROLL_PERIOD_US;
}

/* Advance the marquee once the 200 ms step is due, and service a width retune
   requested by the UI task. Only the media task calls this, so the scroll state,
   the window buffers and audio_title_next_us are written from one task only. */
static void tick_audio_title(void)
{
    int64_t now = esp_timer_get_time();
    /* An exchange rather than a load keeps a retune landing right here from being
       lost. Nothing else clears the flag or touches the buffers. */
    if (__atomic_exchange_n(&audio_title_dirty, 0, __ATOMIC_ACQ_REL)) {
        blit_audio_title_window();
        ESP_LOGI(TAG, "title window resized to %dpx (strip %dpx%s)", __atomic_load_n(&title_w, __ATOMIC_ACQUIRE),
                 audio_title_strip_w,
                 audio_title_strip_w > __atomic_load_n(&title_w, __ATOMIC_ACQUIRE) ? ", scrolling" : "");
        audio_title_next_us = now + TITLE_SCROLL_PERIOD_US;
        return;
    }
    if (audio_title_strip_w <= __atomic_load_n(&title_w, __ATOMIC_ACQUIRE)) return;
    if (now < audio_title_next_us) return;
    audio_title_next_us = now + TITLE_SCROLL_PERIOD_US;
    if (audio_title_period <= 0) return;
    audio_title_offset = (audio_title_offset + TITLE_SCROLL_STEP) % audio_title_period;
    blit_audio_title_window();
}

static void close_audio(void)
{
    audio_file_close(audio);
    audio = NULL;
}

static bool open_audio_index(int index)
{
    close_audio();
    audio_hw_reset_stream();
    if (!sd_ready || counts[KIND_AUDIO] <= 0 || !codec_ready) return false;
    if (index < 0) index = counts[KIND_AUDIO] - 1;
    if (index >= counts[KIND_AUDIO]) index = 0;
    audio_index = index;
    audio = audio_file_open(list_of(KIND_AUDIO)[audio_index].path);
    publish_audio_title();
    if (!audio) {
        snprintf(audio_detail, sizeof(audio_detail), "Cannot open");
        return false;
    }
    return true;
}

static void audio_slice(void)
{
    if (audio_state != 1) return;
    if (!audio && !open_audio_index(audio_index)) {
        audio_state = 0;
        return;
    }
    static int16_t pcm[1152 * 2];
    int channels = 0, hz = 0;
    int frames = audio_file_pull(audio, pcm, 1152, &channels, &hz);
    if (frames > 0 && channels > 0 && hz > 0) {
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
            audio_state = 0;
            return;
        }
        int next = counts[KIND_AUDIO] ? (audio_index + 1) % counts[KIND_AUDIO] : 0;
        if (!open_audio_index(next)) audio_state = 0;
    }
}

bool media_should_yield(void)
{
    return __atomic_load_n(&cmd_audio, __ATOMIC_ACQUIRE) != 0 || __atomic_load_n(&cmd_view, __ATOMIC_ACQUIRE) != 0 ||
           __atomic_load_n(&video_stop, __ATOMIC_ACQUIRE) != 0;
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
        open_audio_index((audio_index + delta) % counts[KIND_AUDIO]);
        audio_state = was_playing && audio ? 1 : 0;
        if (!was_playing) snprintf(audio_detail, sizeof(audio_detail), "Ready %d/%d", audio_index + 1, counts[KIND_AUDIO]);
        return;
    }
    if (audio_state == 1) {
        audio_state = 2;
        snprintf(audio_detail, sizeof(audio_detail), "Paused %d/%d", audio_index + 1, counts[KIND_AUDIO]);
    } else if (audio) {
        audio_state = 1;
    } else if (open_audio_index(audio_index)) {
        audio_state = 1;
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
    if (cmd == 1 || cmd == 2) {
        if (counts[kind] > 0) {
            int delta = cmd == 1 ? 1 : counts[kind] - 1;
            indexes[kind] = (indexes[kind] + delta) % counts[kind];
        }
        text_page = 0;
        decoded_serial = -1;
        if (mode == MEDIA_VIEW_VIDEO) want_video = true;
    } else if (cmd == 3) {
        mode = (mode + 1) % 3;
        text_page = 0;
        decoded_serial = -1;
        want_video = mode == MEDIA_VIEW_VIDEO && counts[KIND_VIDEO] > 0;
    } else if (cmd == 4 || cmd == 5) {
        text_page += cmd == 4 ? 1 : -1;
        decoded_serial = -1;
    } else if (cmd == 6 && mode == MEDIA_VIEW_VIDEO) {
        want_video = counts[KIND_VIDEO] > 0;
        __atomic_store_n(&video_pause, 0, __ATOMIC_RELEASE);
    }
    publish_view_title();
}

static void show_view(void)
{
    if (!view_armed || __atomic_load_n(&video_active, __ATOMIC_ACQUIRE)) return;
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
        decoded_serial = serial;
        return;
    }
    const char *path = list_of(kind)[indexes[kind]].path;
    int out_w = 0, out_h = 0;
    char info[48] = {0};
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
    __atomic_fetch_add(&frame_id, 1, __ATOMIC_RELEASE);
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
        sd_ready = false;
        snprintf(audio_detail, sizeof(audio_detail), "No SD card");
        snprintf(view_detail, sizeof(view_detail), "No SD card");
        int64_t now = esp_timer_get_time();
        static int64_t last_log;
        if (now - last_log > 5000000) {
            last_log = now;
            ESP_LOGW(TAG, "SD mount failed: %s", esp_err_to_name(err));
        }
        return;
    }
    sd_ready = true;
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
    if (codec_ready) audio_hw_set_volume(volume_percent);
    else snprintf(audio_detail, sizeof(audio_detail), "Speaker offline");
    while (true) {
        /* Kept above the SD branch: a width retune must still take effect while
           the card is missing, which is when the title is on screen most. */
        tick_audio_title();
        if (!sd_ready) {
            mount_card();
            if (!sd_ready) {
                vTaskDelay(pdMS_TO_TICKS(2000));
                continue;
            }
        }
        take_audio_cmd();
        take_view_cmd();
        if (want_video && mode == MEDIA_VIEW_VIDEO && counts[KIND_VIDEO] > 0 && frames[0] && frames[1]) {
            if (audio_state == 1) audio_state = 2;
            __atomic_store_n(&video_stop, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&video_active, 1, __ATOMIC_RELEASE);
            want_video = false;
            video_target_t target = {
                .bufs = {frames[0], frames[1]},
                .front = &frame_front,
                .width = &frame_w,
                .height = &frame_h,
                .frame_id = &frame_id,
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
        if (audio_state == 1) audio_slice();
        show_view();
        vTaskDelay(pdMS_TO_TICKS(audio_state == 1 ? 1 : 20));
    }
}

void media_start(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t aw)
{
    (void)aw;
    catalog = heap_caps_calloc(4 * MEDIA_MAX_ITEMS, sizeof(item_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    frames[0] = heap_caps_malloc(MEDIA_MAX_W * MEDIA_MAX_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    frames[1] = heap_caps_malloc(MEDIA_MAX_W * MEDIA_MAX_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    audio_title[0] = heap_caps_malloc((size_t)TITLE_MAX_W * title_h * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    audio_title[1] = heap_caps_malloc((size_t)TITLE_MAX_W * title_h * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    audio_title_strip = heap_caps_malloc((size_t)TITLE_STRIP_MAX * title_h * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    /* Also sized for the widest title: publish_view_title() writes at whatever
       width media_title_area() last published, which may exceed the default. */
    view_title = heap_caps_malloc((size_t)TITLE_MAX_W * title_h * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!catalog || !frames[0] || !frames[1] || !audio_title[0] || !audio_title[1] || !audio_title_strip ||
        !view_title) {
        ESP_LOGE(TAG, "Media buffers were not allocated");
        return;
    }
    /* The windows are pairwise disjoint, so the panel never fetches a buffer
       that the marquee is writing. Publish one of them before the task starts. */
    text_draw_title(audio_title[0], title_w, title_h, "No SD card");
    paint_audio_title("No SD card");
    text_draw_title(view_title, title_w, title_h, "Gallery");
    start_args.bus = bus;
    start_args.aw = aw;
    xTaskCreate(media_task, "media", 32768, &start_args, 4, NULL);
}

bool media_sd_ready(void) { return sd_ready; }
bool media_audio_hw_ready(void) { return codec_ready; }

void media_sd_summary(char *buffer, size_t length)
{
    if (!buffer || length == 0) return;
    if (!sd_ready) snprintf(buffer, length, "no card");
    else snprintf(buffer, length, "%da %dp %dv %dt", counts[KIND_AUDIO], counts[KIND_PICTURE], counts[KIND_VIDEO], counts[KIND_TEXT]);
}

void media_audio_info(media_audio_info_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->state = audio_state;
    out->index = audio_index;
    out->count = counts[KIND_AUDIO];
    out->position_ms = audio ? audio_file_position_ms(audio) : 0;
    out->duration_ms = audio ? audio_file_duration_ms(audio) : 0;
    out->title_id = __atomic_load_n(&audio_title_id, __ATOMIC_ACQUIRE);
    int front = __atomic_load_n(&audio_title_front, __ATOMIC_ACQUIRE);
    out->title_pixels = (front == 0 || front == 1) ? audio_title[front] : NULL;
    out->title_w = __atomic_load_n(&title_w, __ATOMIC_ACQUIRE);
    out->title_h = title_h;
    snprintf(out->detail, sizeof(out->detail), "%s", audio_detail);
}

void media_audio_toggle(void) { __atomic_store_n(&cmd_audio, 1, __ATOMIC_RELEASE); }
void media_audio_next(void) { __atomic_store_n(&cmd_audio, 2, __ATOMIC_RELEASE); }
void media_audio_prev(void) { __atomic_store_n(&cmd_audio, 3, __ATOMIC_RELEASE); }

void media_audio_set_volume(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    volume_percent = percent;
    if (codec_ready) audio_hw_set_volume(percent);
}

int media_audio_volume(void) { return volume_percent; }
media_view_t media_view_get(void) { return (media_view_t)mode; }

void media_view_info(media_view_info_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->mode = (media_view_t)mode;
    int kind = view_kind();
    out->index = indexes[kind];
    out->count = counts[kind];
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
    out->title_pixels = view_title;
    out->title_w = __atomic_load_n(&title_w, __ATOMIC_ACQUIRE);
    out->title_h = title_h;
    snprintf(out->detail, sizeof(out->detail), "%s", view_detail);
}

void media_view_request(int width, int height)
{
    if (width < 16) width = 16;
    if (height < 16) height = 16;
    if (width > MEDIA_MAX_W) width = MEDIA_MAX_W;
    if (height > MEDIA_MAX_H) height = MEDIA_MAX_H;
    __atomic_store_n(&box_w, width, __ATOMIC_RELEASE);
    __atomic_store_n(&box_h, height, __ATOMIC_RELEASE);
    view_armed = 1;
    __atomic_fetch_add(&box_serial, 1, __ATOMIC_RELEASE);
}

void media_view_step(int delta)
{
    __atomic_store_n(&cmd_view, delta >= 0 ? 1 : 2, __ATOMIC_RELEASE);
    __atomic_store_n(&video_stop, 1, __ATOMIC_RELEASE);
}

void media_view_cycle(void)
{
    __atomic_store_n(&cmd_view, 3, __ATOMIC_RELEASE);
    __atomic_store_n(&video_stop, 1, __ATOMIC_RELEASE);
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
    __atomic_store_n(&video_stop, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&video_pause, 0, __ATOMIC_RELEASE);
    want_video = 0;
}

/* Called from the UI task, concurrently with the media task. It only publishes
   the width and raises a flag: blitting from here would race the media task into
   the same back buffer, and audio_title_next_us is a 64-bit value the UI task
   must not split. The media task picks the change up in tick_audio_title(). */
void media_title_area(int width)
{
    if (width < TITLE_MIN_W) width = TITLE_MIN_W;
    if (width > TITLE_MAX_W) width = TITLE_MAX_W;
    if (width == __atomic_load_n(&title_w, __ATOMIC_ACQUIRE)) return;
    __atomic_store_n(&title_w, width, __ATOMIC_RELEASE);
    /* The strip already holds the whole title, so a new window is all it takes. */
    __atomic_store_n(&audio_title_dirty, 1, __ATOMIC_RELEASE);
}
