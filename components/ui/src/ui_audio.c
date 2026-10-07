#include "ui_priv.h"

#include <stdio.h>
#include <string.h>

/* Key-first Audio: large clock/title/status; no transport touch row, no volume
   slider. K0 play/pause (long=back), K1/K2 prev/next (long=vol±). */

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

    media_title_area(content_w, portrait ? 16 : 32);

    const int hero_y = top + 14;
    ui_audio_time_label = ui_label(ui_root, "0:00", 30, UI_TEXT);
    lv_obj_align(ui_audio_time_label, LV_ALIGN_TOP_LEFT, margin, hero_y);

    ui_audio_total_label = ui_label(ui_root, "/ 0:00", 14, UI_TEXT_MUTED);
    lv_obj_align(ui_audio_total_label, LV_ALIGN_TOP_LEFT, margin + 90, hero_y + 14);

    const int meta_y = hero_y + (portrait ? 48 : 44);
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
    lv_obj_align(ui_audio_status_label, LV_ALIGN_TOP_LEFT, margin, meta_y + 20);

    /* Volume as text only — adjusted by K1/K2 long press.
       Portrait stacks hint under Vol so the long English string cannot overflow
       or cover the percentage; landscape keeps Vol left / hint right with a
       shorter line and a capped width. */
    ui_audio_volume_label = ui_label(ui_root, "", 14, UI_TEXT_DIM);
    lv_obj_t *hint = ui_label(ui_root, portrait ? "K0 play - hold back" : "K0 play - K1/K2 - hold vol", 14,
                              UI_TEXT_MUTED);
    if (portrait) {
        lv_obj_set_width(hint, content_w);
        lv_label_set_long_mode(hint, LV_LABEL_LONG_DOT);
        lv_obj_align(ui_audio_volume_label, LV_ALIGN_BOTTOM_LEFT, margin, -margin - 16);
        lv_obj_align(hint, LV_ALIGN_BOTTOM_LEFT, margin, -margin);
    } else {
        lv_obj_set_width(hint, content_w / 2);
        lv_label_set_long_mode(hint, LV_LABEL_LONG_DOT);
        lv_obj_align(ui_audio_volume_label, LV_ALIGN_BOTTOM_LEFT, margin, -margin);
        lv_obj_align(hint, LV_ALIGN_BOTTOM_RIGHT, -margin, -margin);
    }

    /* No touch transport / slider. */
    ui_audio_prev_button = NULL;
    ui_audio_play_button = NULL;
    ui_audio_next_button = NULL;
    ui_audio_play_icon = NULL;

    ui_entrance(ui_audio_time_label, 0, 40);
    ui_entrance(ui_audio_status_label, 0, 60);
    ui_entrance(ui_audio_volume_label, 0, 80);

    char volume_text[16];
    snprintf(volume_text, sizeof(volume_text), "Vol %d%%", ui_audio_volume);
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

static void refresh_title(const media_audio_info_t *info)
{
    const bool text_title = ascii_name(info->title);
    /* Keep Playing/Paused status visible even when the title is a pixel strip. */
    if (ui_audio_status_label) lv_obj_remove_flag(ui_audio_status_label, LV_OBJ_FLAG_HIDDEN);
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
    if (ui_audio_status_label) {
        const char *play = info->state == 1 ? "Playing" : info->state == 2 ? "Paused" : info->detail;
        if (info->state == 1 || info->state == 2) {
            char status[96];
            snprintf(status, sizeof(status), "%s - %s", play, info->detail);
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

    char volume_text[16];
    snprintf(volume_text, sizeof(volume_text), "Vol %d%%", ui_audio_volume);
    ui_set_text(ui_audio_volume_label, volume_text);

    ui_audio_shown_state = info->state;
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
