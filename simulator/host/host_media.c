/* host_media.c — the media.h contract on the host, i.e. a fake media task.
   It reuses the firmware's REAL decoders (picture.c, text_draw.c) against a
   virtual SD card and mirrors the observable behaviour of media.c: the same
   asynchronous contract (frame id + pixels + a published title the UI copies),
   the same command entry points, the same "no card" / "nothing here" /
   "cannot decode" outcomes. What it deliberately does not do: audio output, AVI
   playback and the real SD/FatFS stack. Video mode feeds the picture list as
   MJPEG-ish frames, which is enough to exercise the frame handshake. */
#include "media.h"
#include "media_internal.h"
#include "media_command_queue.h"
#include "host_os.h"

#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "sim_vfs.h"

#include <errno.h>
#include <sys/stat.h>

#define SIM_MAX_ITEMS 64
#define SIM_PATH_LEN 320
#define SIM_NAME_LEN 128
#define SIM_TITLE_MAX_W 320
/* One fixed line height, exactly like media.c: the Audio title never wraps or
   shrinks, it scrolls. */
#define SIM_TITLE_MAX_H 16
#define SIM_TITLE_MIN_W 64
#define SIM_TITLE_SOURCE_MAX 288
/* Marquee: hold at the start, scroll right at a steady rate, hold the end, jump
   back. media.c's TITLE_MARQUEE_* pair. */
#define SIM_MARQUEE_PX_PER_SEC 24
#define SIM_MARQUEE_HOLD_US 900000
#define SIM_VIDEO_FRAME_US 150000

typedef struct {
    char vpath[SIM_PATH_LEN]; /* "/sdcard/PICTURE/a.png": the firmware-style path */
    char name[SIM_NAME_LEN];  /* "a.png" */
    int size;
} sim_item_t;

static sim_item_t s_pics[SIM_MAX_ITEMS];
static sim_item_t s_videos[SIM_MAX_ITEMS];
static sim_item_t s_texts[SIM_MAX_ITEMS];
static sim_item_t s_music[SIM_MAX_ITEMS];
static int s_pic_n;
static int s_video_n;
static int s_text_n;
static int s_music_n;

static CRITICAL_SECTION s_lock;
static media_command_queue_t s_commands;
static uint32_t s_view_epoch;
static volatile LONG s_ready;
static int64_t s_drop_warn_us;
static volatile LONG s_in_view_decode;
static volatile LONG s_decode_yielded;
static HANDLE s_thread;
static volatile LONG s_run;
static volatile LONG s_sd_ready;

/* ---- view state (s_lock) ---- */
static int s_mode = MEDIA_VIEW_PICTURE;
static int s_index[3];
static int s_page;
static int s_pages;
static int s_armed;
static int s_dirty;
static int s_box_w = 296;
static int s_box_h = 104;
static uint16_t *s_buf[2];
static int s_front = -1;
static int s_serial[2];
static int s_serial_next;
static int s_frame_id;
static int s_w;
static int s_h;
static int s_bound = -1;
static char s_detail[72];
static int s_video_paused;
static volatile LONG s_progress = -1;
static int s_video_frames;

/* ---- audio state (s_lock) ----
   What the UI reads is a snapshot, exactly like media.c's atomics: the decoder
   handle below belongs to media_proc alone and is freed on the next track change,
   so publishing it would be a use-after-free waiting to happen. */
static int s_a_index;
static int s_a_state; /* 0 stopped, 1 playing, 2 paused -- media_audio_info().state */
static int s_a_position_ms;
static int s_a_duration_ms;
static char s_a_detail[64];
static uint16_t *s_atitle[2];
static int s_atitle_front = -1;
static int s_atitle_id;
static int s_atitle_w;
static int s_atitle_h = SIM_TITLE_MAX_H;
static int s_atitle_dirty = 1;
static int s_title_req_w = 220;
/* Audio page visibility, published by the UI task. The marquee only runs while
   the page is on screen, mirroring media.c. */
static int s_a_visible;
/* Marquee state: media_proc only, exactly like media.c's audio_title_* block.
   s_aline holds the pre-decoded cells, so a repaint reads no glyph from the
   virtual card. */
static title_line_t *s_aline;
static char s_a_line_src[SIM_TITLE_SOURCE_MAX] = "\x01";
static int s_a_natural_w;
static int s_a_view_w;
static int s_a_offset = -1;
static int s_a_phase;
static int64_t s_a_phase_us;
static int s_a_seen;
static int s_volume = 25;

/* ---- audio playback: media_proc only, like media.c's media task ---- */
static audio_file_t *s_audio;
static int s_a_flush_pending;

/* ------------------------------------------------------------------ scanning */

static bool ext_is(const char *name, const char *const *exts, int count)
{
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    for (int i = 0; i < count; i++) {
        if (host_strcasecmp(dot, exts[i]) == 0) return true;
    }
    return false;
}

typedef enum { KIND_NONE, KIND_PIC, KIND_VIDEO, KIND_TEXT, KIND_MUSIC } sim_kind_t;

static sim_kind_t classify(const char *name)
{
    static const char *const pic[] = { ".png", ".jpg", ".jpeg", ".bmp" };
    static const char *const video[] = { ".avi", ".mjpg", ".mjpeg" };
    static const char *const text[] = { ".txt" };
    static const char *const music[] = { ".mp3", ".flac", ".wav", ".ogg" };
    if (ext_is(name, pic, 4)) return KIND_PIC;
    if (ext_is(name, video, 3)) return KIND_VIDEO;
    if (ext_is(name, text, 1)) return KIND_TEXT;
    if (ext_is(name, music, 4)) return KIND_MUSIC;
    return KIND_NONE;
}

static void add_item(sim_kind_t kind, const char *dir, const char *name, int size)
{
    sim_item_t *list = NULL;
    int *count = NULL;
    switch (kind) {
    case KIND_PIC: list = s_pics; count = &s_pic_n; break;
    case KIND_VIDEO: list = s_videos; count = &s_video_n; break;
    case KIND_TEXT: list = s_texts; count = &s_text_n; break;
    case KIND_MUSIC: list = s_music; count = &s_music_n; break;
    default: return;
    }
    if (*count >= SIM_MAX_ITEMS) return;
    sim_item_t *slot = &list[*count];
    if (dir && dir[0]) snprintf(slot->vpath, sizeof(slot->vpath), "/sdcard/%s/%s", dir, name);
    else snprintf(slot->vpath, sizeof(slot->vpath), "/sdcard/%s", name);
    snprintf(slot->name, sizeof(slot->name), "%s", name);
    slot->size = size;
    (*count)++;
}

static void scan_dir(const char *dir)
{
    char search[SIM_PATH_LEN + 8];
    if (dir && dir[0]) snprintf(search, sizeof(search), "%s/%s/*", sim_vfs_root(), dir);
    else snprintf(search, sizeof(search), "%s/*", sim_vfs_root());

    WIN32_FIND_DATAA found;
    HANDLE h = FindFirstFileA(search, &found);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const sim_kind_t kind = classify(found.cFileName);
        if (kind == KIND_NONE) continue;
        add_item(kind, dir, found.cFileName, (int)found.nFileSizeLow);
    } while (FindNextFileA(h, &found));
    FindClose(h);
}

/* The card is laid out like the real one: media.c walks /sdcard, MUSIC,
   PICTURE, VIDEO and TEXT. */
static void rescan(void)
{
    const bool present = sim_vfs_card_present();
    InterlockedExchange(&s_sd_ready, present ? 1 : 0);
    if (!present) {
        EnterCriticalSection(&s_lock);
        s_pic_n = s_video_n = s_text_n = s_music_n = 0;
        LeaveCriticalSection(&s_lock);
        return;
    }

    EnterCriticalSection(&s_lock);
    s_pic_n = s_video_n = s_text_n = s_music_n = 0;
    LeaveCriticalSection(&s_lock);
    /* Ensure DCIM exists so captures and the picture scan share one root. */
    {
        char dcim[SIM_PATH_LEN];
        snprintf(dcim, sizeof(dcim), "%s/DCIM", sim_vfs_root());
#ifdef _WIN32
        CreateDirectoryA(dcim, NULL);
#else
        mkdir(dcim, 0775);
#endif
    }
    scan_dir("");
    scan_dir("PICTURE");
    scan_dir("DCIM"); /* camera captures; second picture root */
    scan_dir("VIDEO");
    scan_dir("TEXT");
    scan_dir("MUSIC");
}

static int count_for_mode(int mode)
{
    return mode == MEDIA_VIEW_PICTURE ? s_pic_n : mode == MEDIA_VIEW_VIDEO ? s_video_n : s_text_n;
}

static const sim_item_t *item_at(int mode, int index)
{
    const sim_item_t *list = s_pics;
    int n = s_pic_n;
    if (mode == MEDIA_VIEW_VIDEO) {
        list = s_videos;
        n = s_video_n;
    } else if (mode == MEDIA_VIEW_TEXT) {
        list = s_texts;
        n = s_text_n;
    }
    if (n <= 0) return NULL;
    int i = index % n;
    if (i < 0) i += n;
    return &list[i];
}

static void strip_extension(char *out, size_t out_size, const char *name)
{
    snprintf(out, out_size, "%s", name);
    char *dot = strrchr(out, '.');
    if (dot) *dot = '\0';
}

/* ------------------------------------------------------------ view pipeline */

static void publish_view(int back, int width, int height, const char *detail)
{
    EnterCriticalSection(&s_lock);
    s_front = back;
    s_serial[back] = ++s_serial_next;
    s_frame_id = s_serial_next;
    s_w = width;
    s_h = height;
    if (detail) snprintf(s_detail, sizeof(s_detail), "%s", detail);
    LeaveCriticalSection(&s_lock);
}

/* Decodes whatever the current (mode, index, page, box) asks for and publishes
   it. Runs on the media thread only. */
static void decode_current(void)
{
    EnterCriticalSection(&s_lock);
    const int mode = s_mode;
    const int index = s_index[mode];
    const int page = s_page;
    const int box_w = s_box_w;
    const int box_h = s_box_h;
    const uint16_t *front_pixels = s_front >= 0 ? s_buf[s_front] : NULL;
    s_dirty = 0;
    LeaveCriticalSection(&s_lock);

    const int count = count_for_mode(mode);
    const sim_item_t *item = item_at(mode, index);
    if (!item) {
        EnterCriticalSection(&s_lock);
        snprintf(s_detail, sizeof(s_detail), "%s",
                 mode == MEDIA_VIEW_PICTURE ? "No pics" : mode == MEDIA_VIEW_VIDEO ? "No video" : "No text");
        LeaveCriticalSection(&s_lock);
        return;
    }

    /* Never draw over the buffer the UI is still showing. A picture file may be
       the only thing on the card, so when both buffers are bound this pass gives
       up and the next 200 ms refresh (which rebinds or reports -1) retries. */
    int back = (s_front == 0) ? 1 : 0;
    EnterCriticalSection(&s_lock);
    const int serial_back = s_serial[back];
    const bool front_bound = front_pixels && s_bound >= 0 && s_serial[s_front] == s_bound;
    LeaveCriticalSection(&s_lock);
    if (serial_back == s_bound && front_bound) {
        EnterCriticalSection(&s_lock);
        s_dirty = 1;
        LeaveCriticalSection(&s_lock);
        return;
    }

    char info[72] = { 0 };
    int width = 0;
    int height = 0;
    int pages = 1;
    bool ok = false;

    /* Stop before opening a file when another command is waiting or the Gallery
       has gone. An initial request (armed, empty queue) falls through. */
    InterlockedExchange(&s_decode_yielded, 0);
    InterlockedExchange(&s_in_view_decode, 1);
    if (media_should_yield()) {
        InterlockedExchange(&s_in_view_decode, 0);
        EnterCriticalSection(&s_lock);
        s_dirty = 1;
        LeaveCriticalSection(&s_lock);
        return;
    }

    InterlockedExchange(&s_progress, 0);

    if (mode == MEDIA_VIEW_TEXT) {
        ok = text_render_file(item->vpath, page, s_buf[back], box_w, box_h, &pages, info, sizeof(info));
        width = box_w;
        height = box_h;
    } else if (mode == MEDIA_VIEW_VIDEO) {
        /* No AVI decoder here: the picture list stands in for the MJPEG frames. */
        const sim_item_t *frame_item = item_at(MEDIA_VIEW_PICTURE, s_video_frames);
        if (frame_item) {
            ok = image_decode_file(frame_item->vpath, s_buf[back], box_w, box_h, &width, &height, info, sizeof(info));
        }
    } else {
        ok = image_decode_file(item->vpath, s_buf[back], box_w, box_h, &width, &height, info, sizeof(info));
    }
    InterlockedExchange(&s_in_view_decode, 0);
    InterlockedExchange(&s_progress, -1);
    if (!ok && InterlockedCompareExchange(&s_decode_yielded, 0, 0) != 0) {
        EnterCriticalSection(&s_lock);
        s_dirty = 1;
        LeaveCriticalSection(&s_lock);
        return;
    }

    EnterCriticalSection(&s_lock);
    const bool still_wanted = s_mode == mode;
    if (mode == MEDIA_VIEW_TEXT && pages > 0) s_pages = pages;
    LeaveCriticalSection(&s_lock);
    if (!still_wanted) {
        /* The mode changed while decoding: publish nothing, the new pass is queued. */
        EnterCriticalSection(&s_lock);
        s_dirty = 1;
        LeaveCriticalSection(&s_lock);
        return;
    }

    if (!ok) {
        EnterCriticalSection(&s_lock);
        snprintf(s_detail, sizeof(s_detail), "Cannot decode %d/%d", (index % count) + 1, count);
        LeaveCriticalSection(&s_lock);
        return;
    }

    if (mode == MEDIA_VIEW_TEXT) {
        char detail[72];
        snprintf(detail, sizeof(detail), "Ready %d/%d p.%d/%d", (index % count) + 1, count, page + 1, pages);
        publish_view(back, width, height, detail);
    } else {
        char detail[72];
        snprintf(detail, sizeof(detail), "%s %d/%d", mode == MEDIA_VIEW_VIDEO ? "Playing" : "Ready",
                 (index % count) + 1, count);
        publish_view(back, width, height, detail);
    }
}

/* ------------------------------------------------------------ audio pipeline */

/* Offset for the current phase; media.c's title_marquee_offset() on the host. */
static int sim_marquee_offset(int64_t now_us, int distance)
{
    if (distance <= 0) {
        s_a_phase = 0;
        s_a_phase_us = now_us;
        return 0;
    }
    for (;;) {
        int64_t elapsed = now_us - s_a_phase_us;
        if (elapsed < 0) elapsed = 0;
        if (s_a_phase == 0) {
            if (elapsed < SIM_MARQUEE_HOLD_US) return 0;
            s_a_phase = 1;
            s_a_phase_us += SIM_MARQUEE_HOLD_US;
            continue;
        }
        if (s_a_phase == 1) {
            const int offset = (int)(elapsed * SIM_MARQUEE_PX_PER_SEC / 1000000);
            if (offset < distance) return offset;
            s_a_phase = 2;
            s_a_phase_us += (int64_t)distance * 1000000 / SIM_MARQUEE_PX_PER_SEC;
            continue;
        }
        if (elapsed < SIM_MARQUEE_HOLD_US) return distance;
        s_a_phase = 0;
        s_a_phase_us += SIM_MARQUEE_HOLD_US;
    }
}

/* media.c's audio_title_paint(): draw one viewport and publish it. media_proc is
   the only writer, and s_lock is taken only around the commit, never across the
   render -- the host twin of title_mux. */
static void sim_publish_audio_title(int width, int offset)
{
    if (!s_aline) return;
    const int back = (s_atitle_front == 0) ? 1 : 0;
    text_title_render(s_aline, s_atitle[back], width, SIM_TITLE_MAX_H, offset);
    EnterCriticalSection(&s_lock);
    s_atitle_front = back;
    s_atitle_w = width;
    s_atitle_h = SIM_TITLE_MAX_H;
    s_atitle_id++;
    LeaveCriticalSection(&s_lock);
}

static void sim_title_restart(int64_t now_us)
{
    s_a_phase = 0;
    s_a_phase_us = now_us;
    s_a_offset = -1;
}

/* media.c's tick_audio_title(): keep the prepared line in step with the name and
   the box, advance the marquee, and republish only when the integer offset
   changes or something forced a restart. force publishes the boot title even
   though no page has asked for it yet. */
static void tick_audio_title(int64_t now, int force)
{
    EnterCriticalSection(&s_lock);
    const int visible = s_a_visible;
    const int dirty = s_atitle_dirty;
    /* Keep the flag while the page is hidden, exactly like media.c: the repaint it
       asks for must still happen when the page opens. */
    if (visible || force) s_atitle_dirty = 0;
    const int index = s_a_index;
    const int music_n = s_music_n;
    const int req_w = s_title_req_w;
    LeaveCriticalSection(&s_lock);
    if (!visible && !force) {
        s_a_seen = 0;
        return;
    }

    int width = req_w;
    if (width < SIM_TITLE_MIN_W) width = SIM_TITLE_MIN_W;
    if (width > SIM_TITLE_MAX_W) width = SIM_TITLE_MAX_W;

    char text[SIM_NAME_LEN];
    if (music_n > 0) {
        int i = index % music_n;
        if (i < 0) i += music_n;
        strip_extension(text, sizeof(text), s_music[i].name);
    } else {
        snprintf(text, sizeof(text), "No SD card");
    }

    if (dirty) sim_title_restart(now);
    if (!s_a_seen) {
        s_a_seen = 1;
        s_a_view_w = 0;
        sim_title_restart(now);
    }
    if (strcmp(text, s_a_line_src) != 0) {
        title_line_t *line = text_title_prepare(text);
        if (!line) return; /* retried on the next pass, like the board's backoff */
        text_title_free(s_aline);
        s_aline = line;
        s_a_natural_w = text_title_width(line);
        snprintf(s_a_line_src, sizeof(s_a_line_src), "%s", text);
        s_a_view_w = 0;
        sim_title_restart(now);
    }
    if (width != s_a_view_w) {
        s_a_view_w = width;
        sim_title_restart(now);
    }
    if (!s_aline) return;
    const int distance = s_a_natural_w > s_a_view_w ? s_a_natural_w - s_a_view_w : 0;
    const int offset = sim_marquee_offset(now, distance);
    if (offset == s_a_offset) return;
    s_a_offset = offset;
    sim_publish_audio_title(s_a_view_w, offset);
}

/* Boot/card-mount publish: media.c's paint_audio_title(). */
static void paint_audio_title(void) { tick_audio_title(esp_timer_get_time(), 1); }

/* ------------------------------------------------------- audio playback state
   The state machine below is media.c's audio path: an index and a 0/1/2 state the
   UI shows, the decoder's own position and duration as the published progress, and
   the speaker keyed off the state so a pause stops the feed promptly while the PCM
   already buffered stays put. The decoder is the firmware's own audio_dec.c
   (minimp3 / dr_flac / WAV), compiled into the simulator unchanged. */

static void set_audio_detail(const char *format, ...)
{
    char text[64];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    EnterCriticalSection(&s_lock);
    snprintf(s_a_detail, sizeof(s_a_detail), "%s", text);
    LeaveCriticalSection(&s_lock);
}

static int audio_count(void)
{
    EnterCriticalSection(&s_lock);
    const int count = s_music_n;
    LeaveCriticalSection(&s_lock);
    return count;
}

static void set_audio_state(int state)
{
    EnterCriticalSection(&s_lock);
    s_a_state = state;
    LeaveCriticalSection(&s_lock);
    audio_hw_set_active(state == 1);
}

/* The decoder handle belongs to media_proc, so the UI-visible numbers travel as a
   snapshot: refreshed after every command and at the end of every media pass. */
static void publish_audio_progress(void)
{
    const int position = s_audio ? audio_file_position_ms(s_audio) : 0;
    const int duration = s_audio ? audio_file_duration_ms(s_audio) : 0;
    EnterCriticalSection(&s_lock);
    s_a_position_ms = position;
    s_a_duration_ms = duration;
    LeaveCriticalSection(&s_lock);
}

static void close_audio(void)
{
    if (s_audio) {
        audio_file_close(s_audio);
        s_audio = NULL;
    }
    EnterCriticalSection(&s_lock);
    s_a_position_ms = 0;
    s_a_duration_ms = 0;
    LeaveCriticalSection(&s_lock);
}

/* `flush` says whether the audio already buffered belongs to a stream the user is
   done with (it does for a track they picked: waiting it out would be heard as the
   old song playing on) or to the tail of the track that just ended (it does not). */
static bool open_audio_index(int index, bool flush)
{
    close_audio();
    /* Armed, not done: the buffered PCM keeps playing while the new file is opened
       and its first frame decoded -- on a slow card that is where the producer
       stalls, and the device queue has to cover it. */
    if (flush) s_a_flush_pending = 1;
    audio_hw_reset_stream();

    char path[SIM_PATH_LEN];
    int count = 0;
    EnterCriticalSection(&s_lock);
    count = s_music_n;
    if (count > 0) {
        if (index < 0) index = count - 1;
        if (index >= count) index = 0;
        s_a_index = index;
        snprintf(path, sizeof(path), "%s", s_music[index].vpath);
        /* The title is drawn by the next media pass, not here: the same thread feeds
           the speaker, so every millisecond spent drawing before the first PCM is
           pulled is a millisecond the device queue has to cover. */
        s_atitle_dirty = 1;
    }
    LeaveCriticalSection(&s_lock);
    if (count <= 0 || !media_sd_ready() || !audio_hw_ok()) return false;

    s_audio = audio_file_open(path);
    /* Success publishes the fresh duration, failure zeroes the progress that
       belonged to the track just closed. */
    publish_audio_progress();
    if (!s_audio) {
        set_audio_detail("Cannot open");
        /* The decoder only says "no"; the mapped host path and errno say why (a
           missing file, a path the ANSI API cannot express, a decoder that refused
           the container). */
        printf("W (box3_media) open_audio_index: cannot open \"%s\" (host \"%s\"): errno=%d\n", path,
               sim_vfs_host_path(path), errno);
        return false;
    }
    /* The UI's total time now comes from the decoder (frames / rate for WAV and
       FLAC, the frame bitrate for MP3) instead of the size / 128 kbps guess that
       made the displayed length wrong. Logged here so it can be checked against an
       outside measurement without reading pixels off the screen. */
    printf("I (box3_media) open_audio_index: track %d/%d \"%s\" -> %d ms\n", count > 0 ? (s_a_index % count) + 1 : 0,
           count, path, audio_file_duration_ms(s_audio));
    return true;
}

static void audio_slice(void)
{
    if (s_a_state != 1) return;
    if (!s_audio && !open_audio_index(s_a_index, true)) {
        set_audio_state(0);
        return;
    }
    static int16_t pcm[1152 * 2];
    int channels = 0;
    int hz = 0;
    const int frames = audio_file_pull(s_audio, pcm, 1152, &channels, &hz);
    if (frames > 0 && channels > 0 && hz > 0) {
        static int logged_index = -1;
        if (logged_index != s_a_index) {
            logged_index = s_a_index;
            printf("I (box3_media) audio_slice: %d Hz, %d ch, first pull %d frames\n", hz, channels, frames);
        }
        /* A jump drops the old track here, with its replacement already in hand, so
           the switch costs the device queue's 93 ms instead of the file-open time. */
        if (s_a_flush_pending) {
            s_a_flush_pending = 0;
            audio_hw_flush_output();
        }
        audio_hw_write(pcm, frames, channels, hz);
        const int count = audio_count();
        if (count > 0) set_audio_detail("Playing %d/%d", (s_a_index % count) + 1, count);
        return;
    }
    if (frames == 0) {
        const int count = audio_count();
        if (!audio_file_finished(s_audio)) {
            /* The decoder stopped before the end of the file: advancing would
               silently walk through the playlist, so report and stop instead. */
            set_audio_detail("Cannot decode %d/%d", count > 0 ? (s_a_index % count) + 1 : 0, count);
            printf("W (box3_media) audio_slice: decoder stopped before the end of the file\n");
            set_audio_state(0);
            return;
        }
        /* Natural end of a track: the next one is appended behind the audio still
           queued for this one, so the playlist is seamless and nothing is dropped. */
        EnterCriticalSection(&s_lock);
        const int next = s_music_n > 0 ? (s_a_index + 1) % s_music_n : 0;
        LeaveCriticalSection(&s_lock);
        if (!open_audio_index(next, false)) set_audio_state(0);
    }
}

static bool commands_ready(void)
{
    return InterlockedCompareExchange(&s_ready, 0, 0) != 0;
}

static bool command_is_audio(media_command_kind_t kind)
{
    return kind == MEDIA_COMMAND_AUDIO_TOGGLE
        || kind == MEDIA_COMMAND_AUDIO_NEXT
        || kind == MEDIA_COMMAND_AUDIO_PREV;
}

static bool command_is_view(media_command_kind_t kind)
{
    switch (kind) {
    case MEDIA_COMMAND_VIEW_NEXT:
    case MEDIA_COMMAND_VIEW_PREV:
    case MEDIA_COMMAND_VIEW_PAGE_NEXT:
    case MEDIA_COMMAND_VIEW_PAGE_PREV:
    case MEDIA_COMMAND_VIEW_PLAY:
    case MEDIA_COMMAND_VIEW_CYCLE:
        return true;
    case MEDIA_COMMAND_AUDIO_TOGGLE:
    case MEDIA_COMMAND_AUDIO_NEXT:
    case MEDIA_COMMAND_AUDIO_PREV:
        return false;
    }
    return false;
}

static void warn_queue_full(void)
{
    const int64_t now = esp_timer_get_time();
    uint32_t dropped = 0;
    bool warn = false;

    EnterCriticalSection(&s_lock);
    if (s_drop_warn_us == 0 || now - s_drop_warn_us >= 1000000) {
        s_drop_warn_us = now;
        dropped = s_commands.dropped;
        warn = true;
    }
    LeaveCriticalSection(&s_lock);
    if (warn) printf("W (box3_media) command queue full, dropped=%u\n", (unsigned)dropped);
}

static void enqueue_media_command(media_command_kind_t kind, int argument)
{
    media_command_t command;
    bool accepted;

    if (!commands_ready()) return;
    /* Absent card: refuse. Queueing would replay the click after a later rescan. */
    if (!media_sd_ready()) {
        if (command_is_audio(kind)) set_audio_detail("%s", "No SD card");
        return;
    }

    command.kind = kind;
    command.argument = argument;
    EnterCriticalSection(&s_lock);
    /* View presses outside Gallery stay out of the queue; audio does not. */
    if (kind >= MEDIA_COMMAND_VIEW_NEXT && s_armed == 0) {
        LeaveCriticalSection(&s_lock);
        return;
    }
    command.view_epoch = s_view_epoch;
    accepted = media_command_queue_push(&s_commands, command);
    LeaveCriticalSection(&s_lock);
    if (!accepted) warn_queue_full();
}

static void commit_view_command(const media_command_t *command)
{
    /* s_lock is held. Epoch and the live armed flag match the Gallery session. */
    if (command->view_epoch != s_view_epoch || s_armed == 0) return;

    switch (command->kind) {
    case MEDIA_COMMAND_VIEW_NEXT:
    case MEDIA_COMMAND_VIEW_PREV: {
        const int mode = s_mode;
        const int count = count_for_mode(mode);
        if (count > 0) {
            s_index[mode] += command->kind == MEDIA_COMMAND_VIEW_NEXT ? 1 : -1;
            if (s_index[mode] < 0) s_index[mode] += count;
            if (s_index[mode] >= count) s_index[mode] -= count;
        }
        if (mode == MEDIA_VIEW_TEXT) s_page = 0;
        s_video_paused = 0;
        s_dirty = 1;
        break;
    }
    case MEDIA_COMMAND_VIEW_PAGE_NEXT:
    case MEDIA_COMMAND_VIEW_PAGE_PREV:
        s_page += command->kind == MEDIA_COMMAND_VIEW_PAGE_NEXT ? 1 : -1;
        if (s_page < 0) s_page = 0;
        s_dirty = 1;
        break;
    case MEDIA_COMMAND_VIEW_PLAY:
        if (s_mode == MEDIA_VIEW_VIDEO) s_video_paused = !s_video_paused;
        break;
    default:
        break;
    }
}

static void dispatch_audio_command(media_command_kind_t kind)
{
    if (!media_sd_ready()) {
        /* Consumed and refused: leaving the command queued for a card that shows
           up later would replay it against a catalog the user never saw. */
        set_audio_detail("%s", "No SD card");
        return;
    }
    if (!audio_hw_ok()) {
        set_audio_detail("%s", "Speaker offline");
        return;
    }
    const int count = audio_count();
    if (count <= 0) {
        set_audio_detail("%s", "No music");
        return;
    }
    if (kind == MEDIA_COMMAND_AUDIO_NEXT || kind == MEDIA_COMMAND_AUDIO_PREV) {
        EnterCriticalSection(&s_lock);
        const int index = s_a_index;
        LeaveCriticalSection(&s_lock);
        const int delta = kind == MEDIA_COMMAND_AUDIO_NEXT ? 1 : count - 1;
        const bool was_playing = s_a_state == 1;
        /* The user asked for this track: drop what is queued for the old one instead
           of playing it on for another ring's worth. */
        open_audio_index((index + delta) % count, true);
        set_audio_state(was_playing && s_audio ? 1 : 0);
        if (!was_playing) set_audio_detail("Ready %d/%d", (s_a_index % count) + 1, count);
        return;
    }
    if (s_a_state == 1) {
        set_audio_state(2);
        set_audio_detail("Paused %d/%d", (s_a_index % count) + 1, count);
    } else if (s_audio) {
        set_audio_state(1);
    } else if (open_audio_index(s_a_index, true)) {
        set_audio_state(1);
    }
}

static void take_one_command(void)
{
    media_command_t command;
    bool have;

    EnterCriticalSection(&s_lock);
    have = media_command_queue_pop(&s_commands, &command);
    if (have && command_is_view(command.kind)) {
        commit_view_command(&command);
        LeaveCriticalSection(&s_lock);
        return;
    }
    LeaveCriticalSection(&s_lock);
    if (!have) return;
    dispatch_audio_command(command.kind);
}

/* ------------------------------------------------------------------ thread */

void media_camera_control_init(void);
void media_camera_control_poll(bool sd_ready);
void media_capture_catalog_changed(const char *path) { (void)path; rescan(); }
bool media_ready(void) { return InterlockedCompareExchange(&s_run, 1, 1) != 0; }

static DWORD WINAPI media_proc(LPVOID param)
{
    (void)param;
    int64_t last = esp_timer_get_time();
    int64_t last_scan = last;
    int64_t last_video = last;
    int last_audio_index = -1;

    while (InterlockedCompareExchange(&s_run, 1, 1)) {
        media_camera_control_poll(media_sd_ready());
        const int64_t now = esp_timer_get_time();

        if (now - last_scan >= 1000000) {
            last_scan = now;
            rescan();
        }

        /* One command, then progress, then the speaker. The decode below yields
           while another command is queued, so a full queue cannot open every file
           before PCM is fed. */
        take_one_command();
        publish_audio_progress();

        EnterCriticalSection(&s_lock);
        const bool need_decode = s_armed && s_dirty != 0;
        bool need_video_frame = false;
        if (s_armed && s_mode == MEDIA_VIEW_VIDEO && !s_video_paused && s_pic_n > 0 &&
            now - last_video >= SIM_VIDEO_FRAME_US) {
            last_video = now;
            s_video_frames++;
            need_video_frame = true;
        }
        const bool audio_changed = s_a_index != last_audio_index;
        if (audio_changed) {
            last_audio_index = s_a_index;
            s_atitle_dirty = 1;
        }
        const int audio_state = s_a_state;
        LeaveCriticalSection(&s_lock);

        /* Runs every pass, exactly like media.c's tick_audio_title(): it advances
           the marquee while the page is visible and repaints only when the integer
           offset changes. */
        tick_audio_title(now, 0);
        if (need_decode || need_video_frame) decode_current();
        if (audio_state == 1) audio_slice();

        /* The board's media task delays 1 ms while audio is playing and 20 ms
           otherwise; the host's picture decode is far quicker than the board's, so
           the idle cadence stays at the 15 ms this simulator has always used. */
        Sleep(audio_state == 1 ? 1 : 15);
    }
    return 0;
}

/* ------------------------------------------------------------------ public */

void media_start(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t aw)
{
    media_camera_control_init();
    (void)bus;
    (void)aw;
    InitializeCriticalSection(&s_lock);
    media_command_queue_init(&s_commands);

    for (int i = 0; i < 2; i++) {
        s_buf[i] = heap_caps_malloc(MEDIA_MAX_W * MEDIA_MAX_H * 2, 0);
        s_atitle[i] = heap_caps_malloc(SIM_TITLE_MAX_W * SIM_TITLE_MAX_H * 2, 0);
        if (!s_buf[i] || !s_atitle[i]) {
            printf("E (box3_sim) media buffers were not allocated\n");
            return;
        }
    }

    /* The board brings the codec up first and its media task reports "Speaker
       offline" when that fails; the host opens the default output device the same
       way, through the same audio_hw_* contract. */
    const bool speaker_ok = audio_hw_init(NULL, NULL);
    if (speaker_ok) audio_hw_set_volume(s_volume);

    rescan();
    paint_audio_title();
    /* media.c's order: the card mount publishes Ready / No music after the codec
       attempt, so "Speaker offline" only survives while there is no card to report. */
    EnterCriticalSection(&s_lock);
    const int count = s_music_n;
    const bool card = s_sd_ready != 0;
    LeaveCriticalSection(&s_lock);
    if (!card) set_audio_detail("%s", "No SD card");
    else if (count > 0) set_audio_detail("Ready %d/%d", 1, count);
    else set_audio_detail("%s", "No music");

    printf("box3_sim: fake card has %d pics, %d texts, %d videos, %d tracks\n", s_pic_n, s_text_n, s_video_n,
           s_music_n);

    InterlockedExchange(&s_run, 1);
    s_thread = CreateThread(NULL, 32768, media_proc, NULL, 0, NULL);
    /* Command producers stay rejected until this worker exists. */
    if (s_thread != NULL) InterlockedExchange(&s_ready, 1);
}

bool media_sd_ready(void) { return InterlockedCompareExchange(&s_sd_ready, 0, 0) != 0; }

/* The speaker is part of "can this play at all", which is what the Home status
   board (Plan A: Settings merged in) and the frame header read. */
bool media_audio_hw_ready(void) { return audio_hw_ok(); }

void media_sd_summary(char *buffer, size_t length)
{
    if (!buffer || length == 0) return;
    if (!media_sd_ready()) {
        snprintf(buffer, length, "no card");
        return;
    }
    EnterCriticalSection(&s_lock);
    snprintf(buffer, length, "%da %dp %dv %dt", s_music_n, s_pic_n, s_video_n, s_text_n);
    LeaveCriticalSection(&s_lock);
}

void media_audio_info(media_audio_info_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    EnterCriticalSection(&s_lock);
    out->state = s_a_state;
    out->index = s_a_index;
    out->count = s_music_n;
    /* The decoder handle belongs to media_proc, so these are the snapshots it
       publishes, never a live read of a file it may already have closed. */
    out->position_ms = s_a_position_ms;
    out->duration_ms = s_a_duration_ms;
    snprintf(out->detail, sizeof(out->detail), "%s", s_a_detail[0] ? s_a_detail : "Ready");
    LeaveCriticalSection(&s_lock);
}

bool media_audio_title_copy(uint16_t *dst, int dst_cap_w, int dst_cap_h, int *out_w, int *out_h, int *out_id)
{
    if (!dst) return false;
    EnterCriticalSection(&s_lock);
    const int front = s_atitle_front;
    const int width = s_atitle_w;
    const int height = s_atitle_h;
    const int id = s_atitle_id;
    const bool fits = front >= 0 && width >= 1 && height >= 1 && width <= dst_cap_w && height <= dst_cap_h;
    if (fits) memcpy(dst, s_atitle[front], (size_t)width * (size_t)height * sizeof(uint16_t));
    LeaveCriticalSection(&s_lock);
    if (!fits) return false;
    if (out_w) *out_w = width;
    if (out_h) *out_h = height;
    if (out_id) *out_id = id;
    return true;
}

/* Queued for the media pass, one per pass. The UI callback must not touch the
   decoder handle the pass owns. */
void media_audio_toggle(void) { enqueue_media_command(MEDIA_COMMAND_AUDIO_TOGGLE, 0); }
void media_audio_next(void) { enqueue_media_command(MEDIA_COMMAND_AUDIO_NEXT, 0); }
void media_audio_prev(void) { enqueue_media_command(MEDIA_COMMAND_AUDIO_PREV, 0); }

void media_audio_set_volume(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    EnterCriticalSection(&s_lock);
    s_volume = percent;
    LeaveCriticalSection(&s_lock);
    /* No bus and no driver state to reach on the host: the gain is applied when the
       PCM is handed to waveOut, so the UI thread may set it directly. It only ever
       scales this process's samples -- the machine's own volume and mute are not
       touched. */
    audio_hw_set_volume(percent);
}

int media_audio_volume(void) { return s_volume; }

void media_title_area(int width, int height)
{
    /* The Audio line is one fixed 16 px cell whatever the page asks for. */
    (void)height;
    if (width < SIM_TITLE_MIN_W) width = SIM_TITLE_MIN_W;
    if (width > SIM_TITLE_MAX_W) width = SIM_TITLE_MAX_W;
    EnterCriticalSection(&s_lock);
    s_title_req_w = width;
    s_atitle_dirty = 1;
    LeaveCriticalSection(&s_lock);
}

void media_audio_visible(bool visible)
{
    EnterCriticalSection(&s_lock);
    s_a_visible = visible ? 1 : 0;
    if (visible) s_atitle_dirty = 1;
    LeaveCriticalSection(&s_lock);
}

media_view_t media_view_get(void)
{
    EnterCriticalSection(&s_lock);
    const int mode = s_mode;
    LeaveCriticalSection(&s_lock);
    return (media_view_t)mode;
}

void media_view_info(media_view_info_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    EnterCriticalSection(&s_lock);
    out->mode = (media_view_t)s_mode;
    out->index = s_index[s_mode];
    out->count = count_for_mode(s_mode);
    out->page = s_page;
    out->pages = s_pages;
    out->playing = s_mode == MEDIA_VIEW_VIDEO && !s_video_paused;
    out->paused = s_mode == MEDIA_VIEW_VIDEO && s_video_paused;
    out->frame_id = s_frame_id;
    out->width = s_w;
    out->height = s_h;
    out->pixels = s_front >= 0 ? s_buf[s_front] : NULL;
    out->progress = InterlockedCompareExchange(&s_progress, 0, 0);
    snprintf(out->detail, sizeof(out->detail), "%s", s_detail[0] ? s_detail : "Opening SD...");
    LeaveCriticalSection(&s_lock);
}

void media_view_request(int width, int height)
{
    if (width < 16) width = 16;
    if (height < 16) height = 16;
    if (width > MEDIA_MAX_W) width = MEDIA_MAX_W;
    if (height > MEDIA_MAX_H) height = MEDIA_MAX_H;
    if (!commands_ready()) return;
    EnterCriticalSection(&s_lock);
    s_box_w = width;
    s_box_h = height;
    s_armed = 1;
    s_dirty = 1;
    s_view_epoch++;
    media_command_queue_discard_stale_view(&s_commands, s_view_epoch);
    LeaveCriticalSection(&s_lock);
}

void media_view_step(int delta)
{
    enqueue_media_command(delta >= 0 ? MEDIA_COMMAND_VIEW_NEXT : MEDIA_COMMAND_VIEW_PREV, delta);
}

void media_view_page(int delta)
{
    enqueue_media_command(delta >= 0 ? MEDIA_COMMAND_VIEW_PAGE_NEXT : MEDIA_COMMAND_VIEW_PAGE_PREV, delta);
}

void media_view_play_toggle(void)
{
    if (!commands_ready()) return;
    EnterCriticalSection(&s_lock);
    /* Active session is video plus armed. Pause and resume both apply before the next frame. */
    if (s_mode == MEDIA_VIEW_VIDEO && s_armed) {
        s_video_paused = !s_video_paused;
    }
    LeaveCriticalSection(&s_lock);
}

void media_view_halt(void)
{
    if (!commands_ready()) return;
    EnterCriticalSection(&s_lock);
    s_armed = 0;
    s_view_epoch++;
    media_command_queue_discard_stale_view(&s_commands, s_view_epoch);
    LeaveCriticalSection(&s_lock);
}

void media_view_bound(int frame_id)
{
    EnterCriticalSection(&s_lock);
    s_bound = frame_id;
    LeaveCriticalSection(&s_lock);
}

/* ---- hooks the real decoders call back into ---- */

void media_decode_progress(int percent) { InterlockedExchange(&s_progress, percent); }

bool media_should_yield(void)
{
    bool pending;
    bool armed;

    if (!commands_ready()) return false;
    EnterCriticalSection(&s_lock);
    pending = media_command_queue_pending(&s_commands);
    armed = s_armed != 0;
    LeaveCriticalSection(&s_lock);
    /* Pending does not pop. Gallery exit aborts only a view decode in progress. */
    if (pending || (!armed && InterlockedCompareExchange(&s_in_view_decode, 0, 0) != 0)) {
        InterlockedExchange(&s_decode_yielded, 1);
        return true;
    }
    return false;
}

void media_idle_slice(void) {}


/* ---- Camera capture → /sdcard/DCIM (萨尼娅; host twin of capture.c) -------- */

#ifdef _WIN32
#include <direct.h>
#define host_mkdir(path) _mkdir(path)
#else
#define host_mkdir(path) mkdir((path), 0775)
#endif

#define CAPTURE_DIR "/sdcard/DCIM"
#define CAPTURE_PREFIX "IMG_"

static int host_parse_img_number(const char *name)
{
    if (host_strncasecmp(name, CAPTURE_PREFIX, 4) != 0) return -1;
    const char *p = name + 4;
    int n = 0;
    int digits = 0;
    while (digits < 4 && p[digits] >= '0' && p[digits] <= '9') {
        n = n * 10 + (p[digits] - '0');
        ++digits;
    }
    if (digits != 4 || p[digits] != '.') return -1;
    const char *ext = p + digits + 1;
    if (host_strcasecmp(ext, "jpg") != 0 && host_strcasecmp(ext, "jpeg") != 0 &&
        host_strcasecmp(ext, "bmp") != 0) {
        return -1;
    }
    return n;
}

static void host_ensure_dcim(void)
{
    char host_path[SIM_PATH_LEN];
    snprintf(host_path, sizeof(host_path), "%s/DCIM", sim_vfs_root());
#ifdef _WIN32
    CreateDirectoryA(host_path, NULL);
#else
    if (host_mkdir(host_path) != 0 && errno != EEXIST) {
        printf("W (box3_media) mkdir %s failed: errno=%d\n", host_path, errno);
    }
#endif
}

static int host_next_img_number(void)
{
    host_ensure_dcim();
    char search[SIM_PATH_LEN + 8];
    snprintf(search, sizeof(search), "%s/DCIM/*", sim_vfs_root());
    WIN32_FIND_DATAA found;
    HANDLE h = FindFirstFileA(search, &found);
    int max_n = 0;
    if (h == INVALID_HANDLE_VALUE) return 1;
    do {
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        int n = host_parse_img_number(found.cFileName);
        if (n > max_n) max_n = n;
    } while (FindNextFileA(h, &found));
    FindClose(h);
    if (max_n >= 9999) return 9999;
    return max_n + 1;
}

/* stb_image_write v1.16 (public domain / MIT, vendored in simulator/host). Host
   twin of the target's fmt2jpg path: RGB565 LE -> RGB888 -> baseline JPEG q80. */
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image_write.h"
#pragma GCC diagnostic pop

#define CAPTURE_JPEG_QUALITY 80

static void host_jpeg_sink(void *ctx, void *data, int size)
{
    FILE *fp = (FILE *)ctx;
    if (size > 0 && fwrite(data, 1, (size_t)size, fp) != (size_t)size) {
        /* ferror() is checked by the caller. */
    }
}

static esp_err_t host_write_jpeg_rgb565(const char *vpath, const uint16_t *pixels, int width, int height)
{
    if (!pixels || width <= 0 || height <= 0) return ESP_ERR_INVALID_ARG;
    const size_t count = (size_t)width * (size_t)height;
    uint8_t *rgb = (uint8_t *)malloc(count * 3);
    if (!rgb) return ESP_ERR_NO_MEM;
    for (size_t i = 0; i < count; ++i) {
        const uint16_t pix = pixels[i];
        const int r = (pix >> 11) & 0x1f, g = (pix >> 5) & 0x3f, b = pix & 0x1f;
        rgb[i * 3 + 0] = (uint8_t)((r * 255) / 31);
        rgb[i * 3 + 1] = (uint8_t)((g * 255) / 63);
        rgb[i * 3 + 2] = (uint8_t)((b * 255) / 31);
    }
    FILE *fp = fopen(vpath, "wb");
    if (!fp) {
        free(rgb);
        printf("W (box3_media) open %s failed: errno=%d\n", vpath, errno);
        return ESP_FAIL;
    }
    const int ok = stbi_write_jpg_to_func(host_jpeg_sink, fp, width, height, 3, rgb, CAPTURE_JPEG_QUALITY);
    const int ferr = ferror(fp);
    fclose(fp);
    free(rgb);
    if (!ok || ferr) {
        remove(vpath);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t media_capture_save(const camera_still_t *still, char *path_out, size_t path_out_len)
{
    if (!still || !still->data || still->len == 0) return ESP_ERR_INVALID_ARG;
    host_ensure_dcim();
    const int num = host_next_img_number();
    char path[96];
    esp_err_t err;

    snprintf(path, sizeof(path), "%s/%s%04d.JPG", CAPTURE_DIR, CAPTURE_PREFIX, num);
    if (still->is_jpeg) {
        FILE *fp = fopen(path, "wb");
        if (!fp) return ESP_FAIL;
        size_t wrote = fwrite(still->data, 1, still->len, fp);
        fclose(fp);
        err = (wrote == still->len) ? ESP_OK : ESP_FAIL;
    } else {
        if (still->width <= 0 || still->height <= 0) return ESP_ERR_INVALID_ARG;
        const size_t need = (size_t)still->width * (size_t)still->height * sizeof(uint16_t);
        if (still->len < need) return ESP_ERR_INVALID_SIZE;
        err = host_write_jpeg_rgb565(path, (const uint16_t *)still->data, still->width, still->height);
    }

    if (err != ESP_OK) return err;
    if (path_out && path_out_len > 0) snprintf(path_out, path_out_len, "%s", path);
    printf("I (box3_media) capture saved %s (%zu bytes, %s)\n", path, still->len,
           still->is_jpeg ? "jpeg" : "rgb565->jpeg");
    /* Rescan so Gallery sees the new file on the next media pass. */
    rescan();
    return ESP_OK;
}

int media_capture_count(void)
{
    char search[SIM_PATH_LEN + 8];
    snprintf(search, sizeof(search), "%s/DCIM/*", sim_vfs_root());
    WIN32_FIND_DATAA found;
    HANDLE h = FindFirstFileA(search, &found);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int count = 0;
    do {
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (host_parse_img_number(found.cFileName) >= 0) ++count;
    } while (FindNextFileA(h, &found));
    FindClose(h);
    return count;
}
