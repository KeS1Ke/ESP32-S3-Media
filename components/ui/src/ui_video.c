#include "ui_priv.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"

static const char *TAG = "box3_video";

/* Fullscreen AVI/MJPEG player. The media task decodes frames into its two frame
   buffers and owns the audio track; this page only rebinds the published frame.
   K1/K2 select the previous/next file (both start playing), K0 plays/pauses, the
   corner chip returns. No touch transport bar, like the Gallery. */

/* Worst case one status line can hold: name[63] + "  " + two ints + detail[71]. */
#define VIDEO_STATUS_MAX 200

static lv_obj_t *s_image;
static lv_obj_t *s_status;
static lv_image_dsc_t s_dsc;
static lv_timer_t *s_timer;
static int s_shown_frame = -1;
/* Set by video_tick() when it rebinds, consumed by the shell: one paint per new
   frame, right away, instead of leaving it dirty until the display's own refresh
   period comes round. */
static volatile bool s_paint_request;

bool ui_video_paint_requested(void)
{
    if (!s_paint_request) return false;
    s_paint_request = false;
    return true;
}

/* Shrink to fit, never crop or stretch: a frame whose aspect ratio differs from
   the screen keeps its shape and is letterboxed. */
static void apply_scale(void)
{
    if (!s_image || s_dsc.header.w == 0 || s_dsc.header.h == 0) return;
    const uint32_t sx = (uint32_t)ui_screen_w * 256U / s_dsc.header.w;
    const uint32_t sy = (uint32_t)ui_screen_h * 256U / s_dsc.header.h;
    lv_image_set_scale(s_image, sx < sy ? sx : sy);
    lv_obj_align(s_image, LV_ALIGN_CENTER, 0, 0);
}

static void video_back(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    ui_go_back();
}

static void video_delete(lv_event_t *event)
{
    (void)event;
    if (s_timer) lv_timer_delete(s_timer);
    s_timer = NULL;
    s_image = NULL;
    s_status = NULL;
    s_shown_frame = -1;
    s_paint_request = false;
    /* Scaled frames go through LVGL's image cache; release that entry like the
       Gallery does, so a later page cannot reuse a transform of a frame buffer. */
    lv_image_cache_drop(&s_dsc);
    memset(&s_dsc, 0, sizeof(s_dsc));
}

static void video_tick(lv_timer_t *timer)
{
    (void)timer;
    if (!s_image || !s_status) return;
    media_view_info_t info;
    media_view_info(&info);
    if (info.count <= 0) {
        ui_set_text(s_status, info.detail);
        return;
    }
    char line[VIDEO_STATUS_MAX];
    if (info.playing) {
        snprintf(line, sizeof(line), "%s  %d/%d%s", info.name, info.index + 1, info.count,
                 info.paused ? "  Paused" : "");
    } else {
        /* Standing in the mode without a running player is where a damaged or
           unsupported file and "Ended, N frames" become visible. The media task's
           own "%d/%d Video" placeholder only repeats the counter, so it is dropped
           rather than printed twice. */
        char placeholder[32];
        snprintf(placeholder, sizeof(placeholder), "%d/%d Video", info.index + 1, info.count);
        if (strcmp(info.detail, placeholder) == 0) {
            snprintf(line, sizeof(line), "%s  %d/%d", info.name, info.index + 1, info.count);
        } else {
            snprintf(line, sizeof(line), "%s  %d/%d  %s", info.name, info.index + 1, info.count, info.detail);
        }
    }
    ui_set_text(s_status, line);

    if (info.pixels && info.width > 0 && info.frame_id > 0 && info.frame_id != s_shown_frame) {
        ui_bind_rgb565(&s_dsc, info.pixels, info.width, info.height);
        lv_image_set_src(s_image, &s_dsc);
        lv_obj_set_size(s_image, info.width, info.height);
        apply_scale();
        s_shown_frame = info.frame_id;
        /* The media task waits for this before decoding over the other buffer. */
        media_view_bound(info.frame_id);
        s_paint_request = true;
    }
}

void ui_create_video(void)
{
    s_image = NULL;
    s_status = NULL;
    s_shown_frame = -1;
    memset(&s_dsc, 0, sizeof(s_dsc));

    /* Black stage, no masthead: the video is the page. */
    lv_obj_set_style_bg_color(ui_root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_grad_dir(ui_root, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_bg_opa(ui_root, LV_OPA_COVER, 0);

    s_image = lv_image_create(ui_root);
    lv_obj_clear_flag(s_image, LV_OBJ_FLAG_CLICKABLE);

    /* K0 is the transport key here, so the page needs its own touch return. */
    lv_obj_t *back = ui_button(ui_root, LV_SYMBOL_LEFT, 36, 36);
    lv_obj_align(back, LV_ALIGN_TOP_LEFT, 8, 8);
    lv_obj_add_event_cb(back, video_back, LV_EVENT_CLICKED, NULL);

    s_status = ui_label(ui_root, "Opening SD...", 14, 0xEEEEEE);
    lv_obj_set_style_bg_color(s_status, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_status, LV_OPA_50, 0);
    lv_obj_set_style_pad_hor(s_status, 6, 0);
    lv_obj_set_style_pad_ver(s_status, 2, 0);
    lv_obj_set_style_radius(s_status, 4, 0);
    lv_obj_set_width(s_status, ui_screen_w - 2 * UI_MARGIN);
    lv_label_set_long_mode(s_status, LV_LABEL_LONG_DOT);
    lv_obj_align(s_status, LV_ALIGN_BOTTOM_MID, 0, -6);

    /* Holder object: cleaning the screen deletes the page timer with it. */
    lv_obj_t *lifetime = lv_obj_create(ui_root);
    lv_obj_remove_style_all(lifetime);
    lv_obj_set_size(lifetime, 0, 0);
    lv_obj_clear_flag(lifetime, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(lifetime, video_delete, LV_EVENT_DELETE, NULL);
    s_timer = lv_timer_create(video_tick, UI_VIDEO_REFRESH_MS, NULL);

    /* Arm the box first, then declare the mode: the media task starts the file
       the current index points at. */
    media_view_request(ui_screen_w, ui_screen_h);
    media_view_set_mode(MEDIA_VIEW_VIDEO);
    ESP_LOGI(TAG, "Video page (K1/K2 select, K0 play/pause; corner chip returns)");
}
