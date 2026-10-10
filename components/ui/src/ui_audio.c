#include "ui_priv.h"

#include <stdio.h>
#include <string.h>

/* Audio: each debounced press maps to K0 play/pause, K1 previous, K2 next.
   Volume uses the horizontal touch slider; the header returns to the menu. */

/* What ui_refresh_media() last set the shared media timer's period to, so the
   Audio page can speed it up and the others can put it back. */
static uint32_t ui_media_period = UI_MEDIA_REFRESH_MS;

static void refresh_volume(void)
{
    ui_audio_volume = media_audio_volume();
    char text[16];
    snprintf(text, sizeof(text), "Vol %d%%", ui_audio_volume);
    ui_set_text(ui_audio_volume_label, text);
    if (ui_audio_volume_slider && !lv_slider_is_dragged(ui_audio_volume_slider) &&
        lv_slider_get_value(ui_audio_volume_slider) != ui_audio_volume) {
        lv_slider_set_value(ui_audio_volume_slider, ui_audio_volume, LV_ANIM_OFF);
    }
}

static void volume_changed(lv_event_t *event)
{
    lv_obj_t *slider = lv_event_get_target(event);
    media_audio_set_volume((int)lv_slider_get_value(slider));
    refresh_volume();
}

void ui_create_audio(void)
{
    ui_page_header("Audio");
    ui_audio_volume = media_audio_volume();
    const bool portrait = ui_screen_h > ui_screen_w;
    const int margin = UI_MARGIN;
    const int top = UI_HEADER_H + 6;
    const int content_w = ui_screen_w - 2 * margin;

    ui_audio_progress = lv_bar_create(ui_root);
    lv_obj_set_size(ui_audio_progress, content_w, 3);
    lv_obj_set_pos(ui_audio_progress, margin, top);
    lv_obj_clear_flag(ui_audio_progress, LV_OBJ_FLAG_CLICKABLE);
    lv_bar_set_range(ui_audio_progress, 0, 100);
    lv_bar_set_value(ui_audio_progress, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(ui_audio_progress, lv_color_hex(UI_PANEL_DEEP), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(ui_audio_progress, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(ui_audio_progress, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(ui_audio_progress, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(ui_audio_progress, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(ui_audio_progress, 1, LV_PART_INDICATOR);
    ui_audio_disc = NULL;

    /* One bitmap line at one cell height in either orientation: the media task
       draws Latin, CJK and JP with the same font and scrolls a name that is wider
       than this box, so nothing is shrunk, wrapped or cut off. */
    const int title_max_h = UI_AUDIO_TITLE_BUF_H;
    media_title_area(content_w, title_max_h);

    const int hero_y = top + 14;
    ui_audio_time_label = ui_label(ui_root, "0:00", 30, UI_TEXT);
    lv_obj_align(ui_audio_time_label, LV_ALIGN_TOP_LEFT, margin, hero_y);

    ui_audio_total_label = ui_label(ui_root, "/ 0:00", 14, UI_TEXT_MUTED);
    lv_obj_align(ui_audio_total_label, LV_ALIGN_TOP_LEFT, margin + 90, hero_y + 14);

    const int meta_y = hero_y + (portrait ? 48 : 44);
    ui_audio_title_image = lv_image_create(ui_root);
    lv_obj_add_flag(ui_audio_title_image, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_opa(ui_audio_title_image, LV_OPA_TRANSP, 0);
    lv_obj_set_style_image_recolor(ui_audio_title_image, lv_color_black(), 0);
    lv_obj_set_style_image_recolor_opa(ui_audio_title_image, LV_OPA_COVER, 0);
    lv_obj_align(ui_audio_title_image, LV_ALIGN_TOP_LEFT, margin, meta_y);

    ui_audio_status_label = ui_label(ui_root, "Opening SD...", 14, UI_TEXT_MUTED);
    lv_obj_set_width(ui_audio_status_label, content_w);
    lv_label_set_long_mode(ui_audio_status_label, LV_LABEL_LONG_DOT);
    lv_obj_align(ui_audio_status_label, LV_ALIGN_TOP_LEFT, margin, meta_y + title_max_h + 4);

    /* Reserve a 40 px touch row, including the extended hit area, with a 4 px
       gap above the hint. Measure its actual one/two-line height so neither
       orientation relies on a guessed font height. */
    lv_obj_t *hint = ui_label(ui_root, portrait ? "K1 prev   K2 next\nK0 play / pause" :
                                               "K1 prev   K0 play/pause   K2 next", 14, UI_TEXT_MUTED);
    lv_obj_set_width(hint, content_w);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_DOT);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_LEFT, margin, -8);
    lv_obj_update_layout(hint);
    const int volume_center_y = lv_obj_get_y(hint) - 24;
    ui_audio_volume_label = ui_label(ui_root, "", 14, UI_TEXT_DIM);
    lv_obj_set_width(ui_audio_volume_label, 72);
    lv_obj_set_pos(ui_audio_volume_label, margin, volume_center_y - 8);

    const int slider_x = margin + 88;
    ui_audio_volume_slider = lv_slider_create(ui_root);
    lv_obj_remove_style_all(ui_audio_volume_slider);
    lv_obj_set_size(ui_audio_volume_slider, ui_screen_w - slider_x - margin - 8, 8);
    lv_obj_set_pos(ui_audio_volume_slider, slider_x, volume_center_y - 4);
    lv_obj_clear_flag(ui_audio_volume_slider, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_ext_click_area(ui_audio_volume_slider, 16);
    lv_slider_set_range(ui_audio_volume_slider, 0, 100);
    lv_slider_set_value(ui_audio_volume_slider, ui_audio_volume, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(ui_audio_volume_slider, lv_color_hex(UI_PANEL_DEEP), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(ui_audio_volume_slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(ui_audio_volume_slider, 4, LV_PART_MAIN);
    lv_obj_set_style_bg_color(ui_audio_volume_slider, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(ui_audio_volume_slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(ui_audio_volume_slider, 4, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(ui_audio_volume_slider, lv_color_hex(UI_ACCENT), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(ui_audio_volume_slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(ui_audio_volume_slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(ui_audio_volume_slider, 6, LV_PART_KNOB);
    lv_obj_add_event_cb(ui_audio_volume_slider, volume_changed, LV_EVENT_VALUE_CHANGED, NULL);

    /* Track transport stays on the physical keys. */
    ui_audio_prev_button = NULL;
    ui_audio_play_button = NULL;
    ui_audio_next_button = NULL;
    ui_audio_play_icon = NULL;

    ui_entrance(ui_audio_time_label, 0, 40);
    ui_entrance(ui_audio_status_label, 0, 60);
    ui_entrance(ui_audio_volume_label, 0, 80);
    ui_entrance(ui_audio_volume_slider, 0, 80);
    refresh_volume();

    ui_audio_shown_title = -1;
    ui_audio_shown_state = -1;
}

static void format_clock(char *text, size_t length, int milliseconds)
{
    if (milliseconds < 0) milliseconds = 0;
    int seconds = milliseconds / 1000;
    snprintf(text, length, "%d:%02d", seconds / 60, seconds % 60);
}

static void bind_audio_title_mask(lv_image_dsc_t *desc, const uint8_t *mask, int width, int height)
{
    memset(desc, 0, sizeof(*desc));
    desc->header.magic = LV_IMAGE_HEADER_MAGIC;
    desc->header.cf = LV_COLOR_FORMAT_A8;
    desc->header.flags = 0;
    desc->header.w = (uint32_t)width;
    desc->header.h = (uint32_t)height;
    /* A8 is 1 byte per pixel. CONFIG_LV_DRAW_BUF_STRIDE_ALIGN is 1. */
    desc->header.stride = (uint32_t)width;
    desc->data_size = (uint32_t)width * (uint32_t)height;
    desc->data = mask;
}

static bool show_title(lv_obj_t *image, lv_image_dsc_t *desc, uint16_t *buffer, int cap_w, int cap_h,
                       bool (*copy)(uint16_t *, int, int, int *, int *, int *), int *shown_id)
{
    int width = 0;
    int height = 0;
    int id = 0;
    if (!image || !buffer || !ui_audio_title_mask || !copy(buffer, cap_w, cap_h, &width, &height, &id)) return false;
    if (id == *shown_id) return false;
    if (width < 1 || height < 1 || width > cap_w || height > cap_h) return false;
    /* Audio ink is RGB565 0. TITLE_BG and anything else stay transparent. */
    const int pixels = width * height;
    for (int i = 0; i < pixels; ++i) ui_audio_title_mask[i] = buffer[i] == 0 ? 255 : 0;
    bind_audio_title_mask(desc, ui_audio_title_mask, width, height);
    lv_image_set_src(image, desc);
    lv_obj_set_size(image, width, height);
    *shown_id = id;
    return true;
}

static void refresh_title(void)
{
    /* Every title is the media task's bitmap line, so the status line below is
       always visible and always keeps its 4 px gap: there is no second text path
       that could overlay it. */
    if (ui_audio_status_label) lv_obj_remove_flag(ui_audio_status_label, LV_OBJ_FLAG_HIDDEN);
    if (!ui_audio_title_image) return;
    lv_obj_remove_flag(ui_audio_title_image, LV_OBJ_FLAG_HIDDEN);
    show_title(ui_audio_title_image, &ui_audio_title_dsc, ui_audio_title_buf, UI_TITLE_BUF_W,
               UI_AUDIO_TITLE_BUF_H, media_audio_title_copy, &ui_audio_shown_title);
}

static void refresh_audio(const media_audio_info_t *info)
{
    char now[12], total[12], line[32];
    format_clock(now, sizeof(now), info->position_ms);
    format_clock(total, sizeof(total), info->duration_ms);
    ui_set_text(ui_audio_time_label, now);
    if (ui_audio_total_label) {
        snprintf(line, sizeof(line), "/ %s", total);
        ui_set_text(ui_audio_total_label, line);
    }
    if (ui_audio_status_label) {
        if (info->state == 1 || info->state == 2) {
            /* 96 B is provably enough here ("Playing" + " - " + detail[63] = 74 B),
               but only while the state literals stay visible to the compiler: folding
               them into a `play` pointer makes detail[63] look like a possible prefix
               and -Werror=format-truncation rejects the call. */
            char status[96];
            snprintf(status, sizeof(status), "%s - %s",
                     info->state == 1 ? "Playing" : "Paused", info->detail);
            ui_set_text(ui_audio_status_label, status);
        } else {
            ui_set_text(ui_audio_status_label, info->detail);
        }
    }

    if (ui_audio_progress && info->duration_ms > 0) {
        int percent = (int)((int64_t)info->position_ms * 100 / info->duration_ms);
        if (percent < 0) percent = 0;
        if (percent > 100) percent = 100;
        if (lv_bar_get_value(ui_audio_progress) != percent) lv_bar_set_value(ui_audio_progress, percent, LV_ANIM_OFF);
    }

    refresh_volume();

    ui_audio_shown_state = info->state;
    refresh_title();
}

void ui_refresh_media(lv_timer_t *timer)
{
    /* The marquee publishes a new Audio title frame about every 42 ms; every other
       page is served by the 200 ms cadence, so the Gallery timer work is
       unchanged. Only the period is switched, never the timer itself. */
    const uint32_t want = ui_page == PAGE_AUDIO ? UI_AUDIO_REFRESH_MS : UI_MEDIA_REFRESH_MS;
    if (ui_media_period != want) {
        ui_media_period = want;
        lv_timer_set_period(timer, want);
    }
    if (ui_page == PAGE_AUDIO && ui_audio_time_label) {
        media_audio_info_t info;
        media_audio_info(&info);
        refresh_audio(&info);
    }
    if (ui_page == PAGE_GALLERY && ui_gallery_image && ui_gallery_status) {
        media_view_info_t info;
        media_view_info(&info);
        if (info.progress >= 0) {
            char progress[24];
            snprintf(progress, sizeof(progress), "Decoding %d%%", info.progress);
            ui_set_text(ui_gallery_status, progress);
        } else if (info.count > 0) {
            char counter[32];
            snprintf(counter, sizeof(counter), "%d / %d", info.index + 1, info.count);
            ui_set_text(ui_gallery_status, counter);
        } else {
            ui_set_text(ui_gallery_status, info.detail);
        }
        bool show_sd = false;
        if (info.mode == MEDIA_VIEW_PICTURE) show_sd = info.count > 0 && info.pixels && info.width > 0 && info.frame_id > 0;
        else show_sd = info.pixels && info.width > 0 && info.frame_id > 0;
        if (show_sd && info.frame_id != ui_gallery_shown_frame) {
            ui_bind_rgb565(&ui_gallery_image_dsc, info.pixels, info.width, info.height);
            lv_image_set_src(ui_gallery_image, &ui_gallery_image_dsc);
            lv_obj_set_size(ui_gallery_image, info.width, info.height);
            ui_gallery_apply_scale();
            ui_gallery_shown_frame = info.frame_id;
            media_view_bound(info.frame_id);
        }
    }
}
