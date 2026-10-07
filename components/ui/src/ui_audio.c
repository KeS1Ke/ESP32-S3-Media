#include "ui_priv.h"

#include <stdio.h>
#include <string.h>

/* Editorial Audio: hero clock, hairline meta, text transport on paper.
   No vinyl chrome — icons were baked for dark UI and vanish on ink-paper. */

static void slider_style(lv_obj_t *volume, int height)
{
    lv_obj_set_ext_click_area(volume, 12);
    lv_slider_set_range(volume, 0, 100);
    lv_slider_set_value(volume, ui_audio_volume, LV_ANIM_OFF);
    lv_obj_set_style_radius(volume, height / 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(volume, lv_color_hex(UI_PANEL_DEEP), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(volume, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(volume, height / 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(volume, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(volume, LV_GRAD_DIR_NONE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(volume, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(volume, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_bg_color(volume, lv_color_hex(UI_TEXT), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(volume, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_border_width(volume, 0, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(volume, 0, LV_PART_KNOB);
    lv_obj_set_style_pad_all(volume, 3, LV_PART_KNOB);
}

static void transport_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    int action = (int)(intptr_t)lv_event_get_user_data(event);
    if (action < 0) media_audio_prev();
    else if (action > 0) media_audio_next();
    else media_audio_toggle();
}

static void slider_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED) return;
    ui_audio_volume = lv_slider_get_value(lv_event_get_target(event));
    media_audio_set_volume(ui_audio_volume);
    if (ui_audio_volume_label) {
        char text[32];
        snprintf(text, sizeof(text), "%d%%", ui_audio_volume);
        ui_set_text(ui_audio_volume_label, text);
    }
}

static bool ascii_name(const char *text)
{
    if (!text || !*text) return false;
    for (const unsigned char *at = (const unsigned char *)text; *at; ++at) {
        if (*at < 0x20 || *at > 0x7e) return false;
    }
    return true;
}

void ui_create_audio(void)
{
    ui_page_header("Audio");
    ui_audio_volume = media_audio_volume();
    const bool portrait = ui_screen_h > ui_screen_w;
    const int margin = UI_MARGIN;
    const int top = UI_HEADER_H + 6;
    const int content_w = ui_screen_w - 2 * margin;

    /* Quiet progress hairline under masthead — replaces vinyl arc. */
    ui_audio_progress = lv_bar_create(ui_root);
    lv_obj_set_size(ui_audio_progress, content_w, 3);
    lv_obj_set_pos(ui_audio_progress, margin, top);
    lv_bar_set_range(ui_audio_progress, 0, 100);
    lv_bar_set_value(ui_audio_progress, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(ui_audio_progress, lv_color_hex(UI_PANEL_DEEP), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(ui_audio_progress, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(ui_audio_progress, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(ui_audio_progress, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(ui_audio_progress, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(ui_audio_progress, 1, LV_PART_INDICATOR);
    ui_audio_disc = NULL;

    media_title_area(content_w, portrait ? 16 : 32);

    const int hero_y = top + 12;
    ui_audio_time_label = ui_label(ui_root, "0:00", 30, UI_TEXT);
    lv_obj_align(ui_audio_time_label, LV_ALIGN_TOP_LEFT, margin, hero_y);

    ui_audio_total_label = ui_label(ui_root, "/ 0:00", 14, UI_TEXT_MUTED);
    lv_obj_align(ui_audio_total_label, LV_ALIGN_TOP_LEFT, margin + 90, hero_y + 14);

    const int meta_y = hero_y + (portrait ? 44 : 40);
    ui_audio_title_image = lv_image_create(ui_root);
    lv_obj_add_flag(ui_audio_title_image, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(ui_audio_title_image, LV_ALIGN_TOP_LEFT, margin, meta_y);

    ui_audio_title_label = ui_label(ui_root, "", 14, UI_TEXT);
    lv_obj_set_width(ui_audio_title_label, content_w);
    lv_label_set_long_mode(ui_audio_title_label, LV_LABEL_LONG_DOT);
    lv_obj_align(ui_audio_title_label, LV_ALIGN_TOP_LEFT, margin, meta_y);
    lv_obj_add_flag(ui_audio_title_label, LV_OBJ_FLAG_HIDDEN);

    ui_audio_status_label = ui_label(ui_root, "Opening SD...", 14, UI_TEXT_MUTED);
    lv_obj_set_width(ui_audio_status_label, content_w);
    lv_label_set_long_mode(ui_audio_status_label, LV_LABEL_LONG_DOT);
    lv_obj_align(ui_audio_status_label, LV_ALIGN_TOP_LEFT, margin, meta_y + 18);

    lv_obj_t *div = ui_hairline(ui_root, content_w);
    lv_obj_set_pos(div, margin, meta_y + 40);

    const int bh = portrait ? 36 : 32;
    const int vy = ui_screen_h - margin - 36;
    const int ty = portrait ? (meta_y + 50) : (vy - bh - 8);
    ui_audio_prev_button = ui_button(ui_root, "Prev", 64, bh);
    ui_audio_play_button = ui_button_primary(ui_root, "Play", 72, bh);
    ui_audio_next_button = ui_button(ui_root, "Next", 64, bh);
    lv_obj_set_pos(ui_audio_prev_button, margin, ty);
    lv_obj_set_pos(ui_audio_play_button, margin + 72, ty);
    lv_obj_set_pos(ui_audio_next_button, margin + 152, ty);
    ui_audio_play_icon = NULL;

    /* Volume pinned under transport. */
    lv_obj_t *vol_cap = ui_label(ui_root, "Volume", 14, UI_TEXT_MUTED);
    lv_obj_align(vol_cap, LV_ALIGN_TOP_LEFT, margin, vy);

    lv_obj_t *volume = lv_slider_create(ui_root);
    lv_obj_set_size(volume, content_w - 56, 8);
    lv_obj_align(volume, LV_ALIGN_TOP_LEFT, margin, vy + 22);
    slider_style(volume, 8);
    lv_obj_add_event_cb(volume, slider_event, LV_EVENT_VALUE_CHANGED, NULL);

    ui_audio_volume_label = ui_label(ui_root, "", 14, UI_TEXT_DIM);
    lv_obj_align(ui_audio_volume_label, LV_ALIGN_TOP_RIGHT, -margin, vy);

    lv_obj_add_event_cb(ui_audio_prev_button, transport_event, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    lv_obj_add_event_cb(ui_audio_play_button, transport_event, LV_EVENT_CLICKED, (void *)(intptr_t)0);
    lv_obj_add_event_cb(ui_audio_next_button, transport_event, LV_EVENT_CLICKED, (void *)(intptr_t)1);

    ui_entrance(ui_audio_time_label, 0, 40);
    ui_entrance(ui_audio_status_label, 0, 60);
    ui_entrance(ui_audio_prev_button, 0, 90);
    ui_entrance(ui_audio_play_button, 0, 100);
    ui_entrance(ui_audio_next_button, 0, 110);

    char volume_text[16];
    snprintf(volume_text, sizeof(volume_text), "%d%%", ui_audio_volume);
    ui_set_text(ui_audio_volume_label, volume_text);

    ui_audio_shown_title = -1;
    ui_audio_shown_state = -1;
}

static void format_clock(char *text, size_t length, int milliseconds)
{
    if (milliseconds < 0) milliseconds = 0;
    int seconds = milliseconds / 1000;
    snprintf(text, length, "%d:%02d", seconds / 60, seconds % 60);
}

static bool show_title(lv_obj_t *image, lv_image_dsc_t *desc, uint16_t *buffer, int cap_w, int cap_h,
                       bool (*copy)(uint16_t *, int, int, int *, int *, int *), int *shown_id)
{
    int width = 0;
    int height = 0;
    int id = 0;
    if (!image || !buffer || !copy(buffer, cap_w, cap_h, &width, &height, &id)) return false;
    if (id == *shown_id) return false;
    ui_bind_rgb565(desc, buffer, width, height);
    lv_image_set_src(image, desc);
    lv_obj_set_size(image, width, height);
    *shown_id = id;
    return true;
}

static void refresh_transport(const media_audio_info_t *info)
{
    const bool playing = info->state == 1;
    if (info->state != ui_audio_shown_state) {
        ui_audio_shown_state = info->state;
        ui_button_set_text(ui_audio_play_button, playing ? "Pause" : "Play");
    }
    const bool idle = info->count <= 0;
    if (idle) {
        lv_obj_add_state(ui_audio_prev_button, LV_STATE_DISABLED);
        lv_obj_add_state(ui_audio_play_button, LV_STATE_DISABLED);
        lv_obj_add_state(ui_audio_next_button, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(ui_audio_prev_button, LV_STATE_DISABLED);
        lv_obj_remove_state(ui_audio_play_button, LV_STATE_DISABLED);
        lv_obj_remove_state(ui_audio_next_button, LV_STATE_DISABLED);
    }
}

static void refresh_title(const media_audio_info_t *info)
{
    const bool text_title = ascii_name(info->title);
    if (ui_audio_status_label) {
        if (text_title) lv_obj_remove_flag(ui_audio_status_label, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(ui_audio_status_label, LV_OBJ_FLAG_HIDDEN);
    }
    if (text_title) {
        ui_set_text(ui_audio_title_label, info->title);
        lv_obj_remove_flag(ui_audio_title_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ui_audio_title_image, LV_OBJ_FLAG_HIDDEN);
        ui_audio_shown_title = -1;
        return;
    }
    lv_obj_add_flag(ui_audio_title_label, LV_OBJ_FLAG_HIDDEN);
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
    if (ui_audio_status_label) ui_set_text(ui_audio_status_label, info->detail);

    if (ui_audio_progress && info->duration_ms > 0) {
        int percent = (int)((int64_t)info->position_ms * 100 / info->duration_ms);
        if (percent < 0) percent = 0;
        if (percent > 100) percent = 100;
        if (lv_bar_get_value(ui_audio_progress) != percent) lv_bar_set_value(ui_audio_progress, percent, LV_ANIM_OFF);
    }

    char volume_text[16];
    snprintf(volume_text, sizeof(volume_text), "%d%%", ui_audio_volume);
    ui_set_text(ui_audio_volume_label, volume_text);

    refresh_transport(info);
    refresh_title(info);
}

void ui_refresh_media(lv_timer_t *timer)
{
    (void)timer;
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
        } else {
            ui_set_text(ui_gallery_status, info.detail);
        }
        const char *mode_name = info.mode == MEDIA_VIEW_VIDEO ? "Video" : info.mode == MEDIA_VIEW_TEXT ? "Text" : "Pics";
        if (ui_gallery_button_mode != (int)info.mode) {
            ui_button_set_text(ui_gallery_mode_button, mode_name);
            if (info.mode == MEDIA_VIEW_TEXT) ui_button_set_text(ui_gallery_zoom_button, "Pg+");
            else if (info.mode == MEDIA_VIEW_VIDEO) ui_button_set_text(ui_gallery_zoom_button, info.playing && !info.paused ? "Pause" : "Play");
            else ui_button_set_text(ui_gallery_zoom_button, ui_gallery_zoom ? "Fit" : "Zoom");
            ui_gallery_button_mode = (int)info.mode;
            ui_gallery_apply_scale();
        } else if (info.mode == MEDIA_VIEW_VIDEO) {
            ui_button_set_text(ui_gallery_zoom_button, info.playing && !info.paused ? "Pause" : "Play");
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
        if (info.title_id != ui_gallery_shown_title) {
            show_title(ui_gallery_title_image, &ui_gallery_title_dsc, ui_view_title_buf, UI_TITLE_BUF_W,
                       UI_VIEW_TITLE_BUF_H, media_view_title_copy, &ui_gallery_shown_title);
        }
    }
}
