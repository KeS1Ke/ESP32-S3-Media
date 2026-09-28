#include "ui_priv.h"

#include <stdio.h>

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
        snprintf(text, sizeof(text), "Volume %d%%", ui_audio_volume);
        lv_label_set_text(ui_audio_volume_label, text);
    }
}

void ui_create_audio(void)
{
    ui_page_header("Audio");
    ui_audio_volume = media_audio_volume();
    const bool portrait = ui_screen_h > ui_screen_w;
    /* Tell the media task how much room this layout has, so the title is wrapped
       and shrunk to fit instead of being clipped on the narrower portrait screen.
       The title sits at y=50 (just below the 42 px header button at y=6) and the
       transport row at y=150 (portrait) or 124 (landscape); below the title come
       two 16 px rows with 2 px gaps, so the block must stay within 64 px in
       portrait and 38 px in landscape. */
    const int title_max_h = portrait ? 48 : 36;
    media_title_area(ui_screen_w - 20, title_max_h);
    ui_audio_title_image = lv_image_create(ui_root);
    lv_obj_align(ui_audio_title_image, LV_ALIGN_TOP_MID, 0, 50);
    ui_audio_time_label = ui_label(ui_root, "00:00 / 00:00", 14, UI_TEXT);
    /* The title grows to as many lines as the name needs, so the rows below it
       are placed relative to it rather than at fixed offsets. Each label is 16 px
       tall, so the whole stack is title + 2 + 16 + 2 + 16 = title + 36 and stays
       clear of the transport row at y=124 (landscape) / y=150 (portrait). */
    lv_obj_align_to(ui_audio_time_label, ui_audio_title_image, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
    ui_gallery_status = ui_label(ui_root, "Opening SD...", 14, UI_TEXT);
    lv_obj_align_to(ui_gallery_status, ui_audio_time_label, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
    const int y = portrait ? 150 : 124;
    ui_audio_prev_button = ui_button(ui_root, "Prev", 64, 42);
    ui_audio_play_button = ui_button(ui_root, "Play", 64, 42);
    ui_audio_next_button = ui_button(ui_root, "Next", 64, 42);
    lv_obj_align(ui_audio_prev_button, LV_ALIGN_TOP_MID, -72, y);
    lv_obj_align(ui_audio_play_button, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_align(ui_audio_next_button, LV_ALIGN_TOP_MID, 72, y);
    lv_obj_add_event_cb(ui_audio_prev_button, transport_event, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    lv_obj_add_event_cb(ui_audio_play_button, transport_event, LV_EVENT_CLICKED, (void *)(intptr_t)0);
    lv_obj_add_event_cb(ui_audio_next_button, transport_event, LV_EVENT_CLICKED, (void *)(intptr_t)1);
    lv_obj_t *volume = lv_slider_create(ui_root);
    lv_obj_set_size(volume, ui_screen_w - 40, 12);
    lv_obj_align(volume, LV_ALIGN_TOP_MID, 0, portrait ? 230 : 184);
    lv_obj_set_ext_click_area(volume, 14);
    lv_slider_set_range(volume, 0, 100);
    lv_slider_set_value(volume, ui_audio_volume, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(volume, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    lv_obj_add_event_cb(volume, slider_event, LV_EVENT_VALUE_CHANGED, NULL);
    ui_audio_volume_label = ui_label(ui_root, "", 14, UI_TEXT);
    lv_obj_align(ui_audio_volume_label, LV_ALIGN_BOTTOM_MID, 0, -7);
    char volume_text[32];
    snprintf(volume_text, sizeof(volume_text), "Volume %d%%", ui_audio_volume);
    lv_label_set_text(ui_audio_volume_label, volume_text);
    ui_audio_shown_title = -1;
}

static void format_clock(char *text, size_t length, int milliseconds)
{
    if (milliseconds < 0) milliseconds = 0;
    int seconds = milliseconds / 1000;
    snprintf(text, length, "%d:%02d", seconds / 60, seconds % 60);
}

static void show_title(lv_obj_t *image, lv_image_dsc_t *desc, const uint16_t *pixels, int width, int height)
{
    if (!image || !pixels || width < 1 || height < 1) return;
    ui_bind_rgb565(desc, pixels, width, height);
    lv_image_set_src(image, desc);
    lv_obj_set_size(image, width, height);
}

void ui_refresh_media(lv_timer_t *timer)
{
    (void)timer;
    if (ui_page == PAGE_AUDIO && ui_audio_time_label) {
        media_audio_info_t info;
        media_audio_info(&info);
        char now[12], total[12], line[48];
        format_clock(now, sizeof(now), info.position_ms);
        format_clock(total, sizeof(total), info.duration_ms);
        snprintf(line, sizeof(line), "%s / %s", now, total);
        lv_label_set_text(ui_audio_time_label, line);
        if (ui_gallery_status) lv_label_set_text(ui_gallery_status, info.detail);
        ui_button_set_text(ui_audio_play_button, info.state == 1 ? "Pause" : "Play");
        if (info.count <= 0) {
            lv_obj_add_state(ui_audio_prev_button, LV_STATE_DISABLED);
            lv_obj_add_state(ui_audio_play_button, LV_STATE_DISABLED);
            lv_obj_add_state(ui_audio_next_button, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(ui_audio_prev_button, LV_STATE_DISABLED);
            lv_obj_remove_state(ui_audio_play_button, LV_STATE_DISABLED);
            lv_obj_remove_state(ui_audio_next_button, LV_STATE_DISABLED);
        }
        if (info.title_id != ui_audio_shown_title) {
            show_title(ui_audio_title_image, &ui_audio_title_dsc, info.title_pixels, info.title_w, info.title_h);
            ui_audio_shown_title = info.title_id;
            /* The title's height changes with the name, so re-stack the rows under
               it now that its size is known. Same 2 px gap as the create path, so
               the status row cannot creep into the transport buttons. */
            if (ui_audio_time_label) {
                lv_obj_align_to(ui_audio_time_label, ui_audio_title_image, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
                if (ui_gallery_status) {
                    lv_obj_align_to(ui_gallery_status, ui_audio_time_label, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
                }
            }
        }
    }
    if (ui_page == PAGE_GALLERY && ui_gallery_image && ui_gallery_status) {
        media_view_info_t info;
        media_view_info(&info);
        lv_label_set_text(ui_gallery_status, info.detail);
        const char *mode_name = info.mode == MEDIA_VIEW_VIDEO ? "Video" : info.mode == MEDIA_VIEW_TEXT ? "Text" : "Pics";
        if (ui_gallery_button_mode != (int)info.mode) {
            ui_button_set_text(ui_gallery_mode_button, mode_name);
            if (info.mode == MEDIA_VIEW_TEXT) ui_button_set_text(ui_gallery_zoom_button, "Pg+");
            else if (info.mode == MEDIA_VIEW_VIDEO) ui_button_set_text(ui_gallery_zoom_button, info.playing && !info.paused ? "Pause" : "Play");
            else ui_button_set_text(ui_gallery_zoom_button, ui_gallery_zoom ? "Fit" : "Zoom");
            ui_gallery_button_mode = (int)info.mode;
            /* The Pics zoom scale must not leak into the new mode. */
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
            /* Report the frame on screen so neither a video frame nor a picture
               is decoded over this buffer before the next rebind. */
            media_view_bound(info.frame_id);
        }
        if (info.title_id != ui_gallery_shown_title) {
            show_title(ui_gallery_title_image, &ui_gallery_title_dsc, info.title_pixels, info.title_w, info.title_h);
            ui_gallery_shown_title = info.title_id;
        }
    }
}
