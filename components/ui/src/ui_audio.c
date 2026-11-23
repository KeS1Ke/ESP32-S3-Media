#include "ui_priv.h"

#include <stdio.h>
#include <string.h>

/* Audio: each debounced press maps to K0 play/pause, K1 previous, K2 next.
   Volume uses the horizontal touch slider; the header returns to the menu. */

/* What ui_refresh_media() last set the shared media timer's period to, so the
   Audio page can speed it up and the others can put it back. */
static uint32_t ui_media_period = UI_MEDIA_REFRESH_MS;
static int s_last_playing = -1;

static void refresh_volume(void)
{
    const int volume = media_audio_volume();
    char text[16];
    snprintf(text, sizeof(text), "Vol %d%%", volume);
    ui_set_text(ui_audio_volume_label, text);
    if (!lv_slider_is_dragged(ui_audio_volume_slider) &&
        lv_slider_get_value(ui_audio_volume_slider) != volume) {
        lv_slider_set_value(ui_audio_volume_slider, volume, LV_ANIM_OFF);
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
    s_last_playing = -1;
    const int volume = media_audio_volume();
    const bool portrait = ui_screen_h > ui_screen_w;
    const int margin = UI_MARGIN;
    const int card_y = UI_HEADER_H + (portrait ? 12 : 6);
    const int content_w = ui_screen_w - 2 * margin;
    const int card_pad = 12;
    const int inner_w = content_w - 2 * (card_pad + 1);

    /* One bitmap line at one cell height in either orientation: the media task
       draws Latin, CJK and JP with the same font and scrolls a name that is wider
       than this box, so nothing is shrunk, wrapped or cut off. */
    const int title_max_h = UI_AUDIO_TITLE_BUF_H;
    media_title_area(inner_w, title_max_h);

    const int title_y = 35 + (portrait ? 10 : 6);
    const int status_y = title_y + title_max_h + (portrait ? 8 : 6);
    const int progress_y = status_y + 15 + (portrait ? 12 : 8);
    const int card_h = progress_y + 6 + 2 * (card_pad + 1);

    lv_obj_t *card = ui_card(ui_root, content_w, card_h);
    lv_obj_set_pos(card, margin, card_y);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_PANEL), 0);
    lv_obj_set_style_pad_all(card, card_pad, 0);

    ui_audio_time_label = ui_label(card, "0:00", 32, UI_TEXT);
    lv_obj_set_pos(ui_audio_time_label, 0, 0);

    ui_audio_total_label = ui_label(card, "/ 0:00", 14, UI_TEXT_MUTED);
    lv_obj_update_layout(ui_audio_time_label);
    lv_obj_align_to(ui_audio_total_label, ui_audio_time_label, LV_ALIGN_OUT_RIGHT_BOTTOM, 8, -3);

    ui_audio_title_image = lv_image_create(card);
    lv_obj_add_flag(ui_audio_title_image, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_opa(ui_audio_title_image, LV_OPA_TRANSP, 0);
    lv_obj_set_style_image_recolor(ui_audio_title_image, lv_color_hex(UI_TEXT), 0);
    lv_obj_set_style_image_recolor_opa(ui_audio_title_image, LV_OPA_COVER, 0);
    lv_obj_set_pos(ui_audio_title_image, 0, title_y);

    ui_audio_status_label = ui_label(card, "Opening SD...", 12, UI_TEXT_DIM);
    ui_single_line_dot(ui_audio_status_label, inner_w);
    lv_obj_set_pos(ui_audio_status_label, 0, status_y);

    ui_audio_progress = ui_pill_bar(card, inner_w, 6);
    lv_obj_set_pos(ui_audio_progress, 0, progress_y);

    /* Reserve a 40 px touch row, including the extended hit area, with a 4 px
       gap above the hint. Measure its actual one/two-line height so neither
       orientation relies on a guessed font height. */
    lv_obj_t *hint = ui_label(ui_root, portrait ? "K1 prev   K2 next\nK0 play / pause" :
                                               "K1 prev   K0 play/pause   K2 next", 12, UI_TEXT_MUTED);
    lv_obj_set_width(hint, content_w);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_DOT);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_LEFT, margin, -8);
    lv_obj_update_layout(hint);
    const int volume_center_y = lv_obj_get_y(hint) - 24;
    ui_audio_volume_label = ui_label(ui_root, "", 12, UI_TEXT_DIM);
    lv_obj_set_width(ui_audio_volume_label, 68);
    lv_obj_set_pos(ui_audio_volume_label, margin, volume_center_y - 7);

    const int slider_x = margin + 74;
    ui_audio_volume_slider = lv_slider_create(ui_root);
    lv_obj_remove_style_all(ui_audio_volume_slider);
    lv_obj_set_size(ui_audio_volume_slider, ui_screen_w - slider_x - margin - 8, 8);
    lv_obj_set_pos(ui_audio_volume_slider, slider_x, volume_center_y - 4);
    lv_obj_clear_flag(ui_audio_volume_slider, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_ext_click_area(ui_audio_volume_slider, 16);
    lv_slider_set_range(ui_audio_volume_slider, 0, 100);
    lv_slider_set_value(ui_audio_volume_slider, volume, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(ui_audio_volume_slider, lv_color_hex(UI_PANEL_DEEP), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(ui_audio_volume_slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(ui_audio_volume_slider, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(ui_audio_volume_slider, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(ui_audio_volume_slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(ui_audio_volume_slider, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(ui_audio_volume_slider, lv_color_hex(UI_ACCENT), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(ui_audio_volume_slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(ui_audio_volume_slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(ui_audio_volume_slider, 6, LV_PART_KNOB);
    lv_obj_add_event_cb(ui_audio_volume_slider, volume_changed, LV_EVENT_VALUE_CHANGED, NULL);

    ui_entrance(card, 30);
    ui_entrance(ui_audio_volume_label, 70);
    ui_entrance(ui_audio_volume_slider, 70);
    refresh_volume();

    ui_audio_shown_title = -1;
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

static void refresh_title(void)
{
    int width = 0;
    int height = 0;
    int id = 0;
    if (!ui_audio_title_buf || !ui_audio_title_mask ||
        !media_audio_title_copy(ui_audio_shown_title, ui_audio_title_buf, UI_TITLE_BUF_W, UI_AUDIO_TITLE_BUF_H, &width, &height, &id)) return;
    /* Audio ink is RGB565 0. TITLE_BG and anything else stay transparent. */
    const int pixels = width * height;
    for (int i = 0; i < pixels; ++i) ui_audio_title_mask[i] = ui_audio_title_buf[i] == 0 ? 255 : 0;
    bind_audio_title_mask(&ui_audio_title_dsc, ui_audio_title_mask, width, height);
    lv_image_set_src(ui_audio_title_image, &ui_audio_title_dsc);
    lv_obj_set_size(ui_audio_title_image, width, height);
    lv_obj_remove_flag(ui_audio_title_image, LV_OBJ_FLAG_HIDDEN);
    ui_audio_shown_title = id;
}

static void refresh_audio(const media_audio_info_t *info)
{
    char now[12], total[12], line[32];
    format_clock(now, sizeof(now), info->position_ms);
    format_clock(total, sizeof(total), info->duration_ms);
    const char *prev_time = lv_label_get_text(ui_audio_time_label);
    const bool time_changed = !prev_time || strcmp(prev_time, now) != 0;
    ui_set_text(ui_audio_time_label, now);
    snprintf(line, sizeof(line), "/ %s", total);
    ui_set_text(ui_audio_total_label, line);
    if (time_changed) {
        lv_obj_update_layout(ui_audio_time_label);
        lv_obj_align_to(ui_audio_total_label, ui_audio_time_label, LV_ALIGN_OUT_RIGHT_BOTTOM, 8, -3);
    }

    const int playing = info->state == 1 ? 1 : 0;
    if (playing != s_last_playing) {
        s_last_playing = playing;
        lv_obj_set_style_text_color(ui_audio_status_label,
                                    lv_color_hex(playing ? UI_ACCENT : UI_TEXT_DIM), 0);
    }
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

    if (info->duration_ms > 0) {
        int percent = (int)((int64_t)info->position_ms * 100 / info->duration_ms);
        if (percent < 0) percent = 0;
        if (percent > 100) percent = 100;
        if (lv_bar_get_value(ui_audio_progress) != percent) lv_bar_set_value(ui_audio_progress, percent, LV_ANIM_OFF);
    }

    refresh_volume();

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
        const char *override = NULL;
        media_view_info(&info);
        if (ui_gallery_status_override(&override)) {
            ui_set_text(ui_gallery_status, override);
        } else if (strcmp(info.detail, "Delete failed") == 0) {
            ui_set_text(ui_gallery_status, info.detail);
        } else if (info.progress >= 0) {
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
        if (info.count <= 0) {
            if (ui_gallery_shown_frame > 0) ui_gallery_show_placeholder();
        }
        const bool show_sd = info.count > 0 && info.pixels && info.width > 0 && info.frame_id > 0;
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
