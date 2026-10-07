#include "ui_priv.h"

#include <stdio.h>
#include <string.h>

/* The Audio page reads as a CD deck: the disc is the hero, the ring around it is
   the track position, and the transport is three round controls. The track name
   is drawn with LVGL's proportional face when the media task publishes a plain
   ASCII name, and with the media task's pixel copy when it does not -- Montserrat
   carries Latin glyphs only, so a CJK or JP name has to stay a bitmap.
   The glyphs on the buttons are bitmaps too: LVGL's bundled Montserrat faces
   carry no icon glyphs, so there is no LV_SYMBOL_PLAY to fall back on. */

enum { TRANSPORT_PREV, TRANSPORT_PLAY, TRANSPORT_PAUSE, TRANSPORT_NEXT };

static const uint8_t *const transport_blob[4] = {
    _binary_transport_prev_rgb565a8_start,
    _binary_transport_play_rgb565a8_start,
    _binary_transport_pause_rgb565a8_start,
    _binary_transport_next_rgb565a8_start,
};
/* The two side steps never change glyph, so one descriptor each. The play button
   swaps between PLAY and PAUSE, so it uses ui_audio_play_icon_dsc instead: a
   descriptor carries a single source. */
enum { SIDE_PREV, SIDE_NEXT };
static lv_image_dsc_t side_dsc[2];

/* Slimmer than the old page's bar and without the knob's shadow: on this screen
   the ring around the disc is the loud element, the volume should read as a
   hairline under it. */
static void slider_style(lv_obj_t *volume, int height)
{
    lv_obj_set_ext_click_area(volume, 12);
    lv_slider_set_range(volume, 0, 100);
    lv_slider_set_value(volume, ui_audio_volume, LV_ANIM_OFF);
    lv_obj_set_style_radius(volume, height / 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(volume, lv_color_hex(UI_PANEL_DEEP), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(volume, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(volume, height / 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(volume, lv_color_hex(UI_ACCENT_DEEP), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(volume, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(volume, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(volume, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(volume, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_bg_color(volume, lv_color_hex(UI_TEXT), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(volume, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_border_color(volume, lv_color_hex(UI_ACCENT), LV_PART_KNOB);
    lv_obj_set_style_border_width(volume, 2, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(volume, 0, LV_PART_KNOB);
    lv_obj_set_style_pad_all(volume, 2, LV_PART_KNOB);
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

/* A name LVGL can draw: printable ASCII only. Anything else (a CJK or JP name,
   or a truncated multi-byte tail) goes to the pixel fallback instead of being
   rendered as missing glyph boxes. */
static bool ascii_name(const char *text)
{
    if (!text || !*text) return false;
    for (const unsigned char *at = (const unsigned char *)text; *at; ++at) {
        if (*at < 0x20 || *at > 0x7e) return false;
    }
    return true;
}

/* The disc and the ring around it, shared by both orientations: portrait has to
   fit a title, a clock, the transport row and the volume row under it, so the
   disc does not grow on the taller screen. */
static void create_disc(int x, int y)
{
    /* Position ring first: it is the backdrop, and the disc must cover its inner
       edge rather than the other way round. */
    ui_audio_progress = lv_arc_create(ui_root);
    lv_obj_set_size(ui_audio_progress, UI_DISC_EDGE + 16, UI_DISC_EDGE + 16);
    lv_obj_align(ui_audio_progress, LV_ALIGN_TOP_LEFT, x - 8, y - 8);
    /* Not a control: touches must reach whatever is under it, and the media task
       has no seek command to drive from a drag anyway. */
    lv_obj_remove_flag(ui_audio_progress, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(ui_audio_progress, NULL, LV_PART_KNOB);
    lv_arc_set_rotation(ui_audio_progress, 270);
    lv_arc_set_bg_angles(ui_audio_progress, 0, 360);
    lv_arc_set_range(ui_audio_progress, 0, 100);
    lv_arc_set_value(ui_audio_progress, 0);
    lv_obj_set_style_bg_opa(ui_audio_progress, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(ui_audio_progress, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(ui_audio_progress, 0, LV_PART_MAIN);
    lv_obj_set_style_arc_width(ui_audio_progress, 4, LV_PART_MAIN);
    /* The track has to read against the page's own near-black navy: UI_PANEL at
       OPA_70 lands within a few levels of the backdrop and disappears entirely on
       a real 16-bit panel. A muted-light ring at low opacity keeps it visible
       without competing with the accent indicator on top of it. */
    lv_obj_set_style_arc_color(ui_audio_progress, lv_color_hex(UI_TEXT_MUTED), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(ui_audio_progress, LV_OPA_45, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(ui_audio_progress, true, LV_PART_MAIN);
    lv_obj_set_style_arc_width(ui_audio_progress, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(ui_audio_progress, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(ui_audio_progress, true, LV_PART_INDICATOR);

    ui_audio_disc = lv_image_create(ui_root);
    ui_bind_rgb565a8(&ui_audio_disc_dsc,
                     ui_accent_cyan ? _binary_disc_132_cyan_rgb565a8_start : _binary_disc_132_rgb565a8_start,
                     UI_DISC_EDGE, UI_DISC_EDGE);
    lv_image_set_src(ui_audio_disc, &ui_audio_disc_dsc);
    lv_obj_align(ui_audio_disc, LV_ALIGN_TOP_LEFT, x, y);
    ui_entrance(ui_audio_disc, 6, 0);
    ui_entrance(ui_audio_progress, 6, 0);
}

void ui_create_audio(void)
{
    ui_page_header("Audio");
    ui_audio_volume = media_audio_volume();
    const bool portrait = ui_screen_h > ui_screen_w;

    if (portrait) {
        /* 240x320: disc on top, then title, clock, transport, volume -- the
           status line has no room here and is landscape-only; the combined clock
           carries the duration instead. */
        create_disc((ui_screen_w - UI_DISC_EDGE) / 2, 56);

        /* One 16 px line: the pixel fallback is the same height as the text label
           it replaces, and the clock starts at y=220. Two lines would run into
           it. */
        media_title_area(ui_screen_w - 24, 16);

        ui_audio_title_image = lv_image_create(ui_root);
        lv_obj_add_flag(ui_audio_title_image, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(ui_audio_title_image, LV_ALIGN_TOP_MID, 0, 200);
        ui_audio_title_label = ui_label(ui_root, "", 14, UI_TEXT);
        lv_obj_set_width(ui_audio_title_label, ui_screen_w - 24);
        lv_label_set_long_mode(ui_audio_title_label, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(ui_audio_title_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(ui_audio_title_label, LV_ALIGN_TOP_MID, 0, 200);
        lv_obj_add_flag(ui_audio_title_label, LV_OBJ_FLAG_HIDDEN);

        ui_audio_time_label = ui_label(ui_root, "00:00 / 00:00", 32, UI_TEXT);
        lv_obj_align(ui_audio_time_label, LV_ALIGN_TOP_MID, 0, 220);
        /* One clock line instead of a clock and a total: the width is there for
           "0:00 / 0:00" at 32 px, the height is not. */
        ui_audio_total_label = NULL;
        ui_audio_status_label = NULL;

        const int y = 262;
        ui_audio_prev_button = ui_icon_button(ui_root, &side_dsc[SIDE_PREV], transport_blob[TRANSPORT_PREV],
                                              UI_TRANSPORT_ICON_EDGE, 44, false);
        ui_audio_play_button = ui_icon_button(ui_root, &ui_audio_play_icon_dsc, transport_blob[TRANSPORT_PLAY],
                                              UI_TRANSPORT_ICON_EDGE, 44, true);
        ui_audio_next_button = ui_icon_button(ui_root, &side_dsc[SIDE_NEXT], transport_blob[TRANSPORT_NEXT],
                                              UI_TRANSPORT_ICON_EDGE, 44, false);
        lv_obj_align(ui_audio_prev_button, LV_ALIGN_TOP_MID, -58, y);
        lv_obj_align(ui_audio_play_button, LV_ALIGN_TOP_MID, 0, y);
        lv_obj_align(ui_audio_next_button, LV_ALIGN_TOP_MID, 58, y);
        ui_audio_play_icon = lv_obj_get_child(ui_audio_play_button, 0);

        lv_obj_t *vol_tray = lv_obj_create(ui_root);
        lv_obj_remove_style_all(vol_tray);
        lv_obj_set_size(vol_tray, ui_screen_w - 12, 26);
        lv_obj_align(vol_tray, LV_ALIGN_TOP_MID, 0, 300);
        lv_obj_set_style_radius(vol_tray, 13, 0);
        lv_obj_set_style_bg_color(vol_tray, lv_color_hex(UI_PANEL), 0);
        lv_obj_set_style_bg_opa(vol_tray, LV_OPA_65, 0);
        lv_obj_set_style_border_color(vol_tray, lv_color_hex(UI_HAIRLINE), 0);
        lv_obj_set_style_border_opa(vol_tray, LV_OPA_10, 0);
        lv_obj_set_style_border_width(vol_tray, 1, 0);
        lv_obj_clear_flag(vol_tray, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *caption = ui_label(vol_tray, "Vol", 14, UI_TEXT_MUTED);
        lv_obj_align(caption, LV_ALIGN_LEFT_MID, 8, 0);
        lv_obj_t *volume = lv_slider_create(vol_tray);
        lv_obj_set_size(volume, ui_screen_w - 100, 8);
        lv_obj_align(volume, LV_ALIGN_LEFT_MID, 36, 0);
        slider_style(volume, 8);
        ui_audio_volume_label = ui_label(vol_tray, "", 14, UI_TEXT_DIM);
        lv_obj_align(ui_audio_volume_label, LV_ALIGN_RIGHT_MID, -8, 0);
        ui_entrance(vol_tray, 0, 150);
        lv_obj_add_event_cb(volume, slider_event, LV_EVENT_VALUE_CHANGED, NULL);
    } else {
        /* 320x240: disc on the left, the track meta stacked beside it. */
        create_disc(10, 76);

        /* Glass plate behind the meta + transport column so Audio matches Home. */
        lv_obj_t *meta = ui_card(ui_root, ui_screen_w - 156, 130);
        lv_obj_set_pos(meta, 150, 68);
        lv_obj_set_style_pad_all(meta, 8, 0);
        ui_entrance(meta, 8, 40);

        /* The pixel fallback wraps at whatever box it is given and shrinks the
           glyphs until the lines fit: at 16 px a CJK name came out as two 8 px
           rows, smaller than the status line next to it. Two full 16 px lines
           need 32 px, which is exactly the gap between the title and the clock,
           so the status line steps aside while a bitmap title is on screen. */
        media_title_area(ui_screen_w - 174, 32);

        ui_audio_title_image = lv_image_create(ui_root);
        lv_obj_add_flag(ui_audio_title_image, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(ui_audio_title_image, LV_ALIGN_TOP_LEFT, 158, 74);
        ui_audio_title_label = ui_label(ui_root, "", 14, UI_TEXT);
        lv_obj_set_width(ui_audio_title_label, ui_screen_w - 174);
        lv_label_set_long_mode(ui_audio_title_label, LV_LABEL_LONG_DOT);
        lv_obj_align(ui_audio_title_label, LV_ALIGN_TOP_LEFT, 158, 74);
        lv_obj_add_flag(ui_audio_title_label, LV_OBJ_FLAG_HIDDEN);

        ui_audio_status_label = ui_label(ui_root, "Opening SD...", 14, UI_TEXT_MUTED);
        lv_obj_set_width(ui_audio_status_label, ui_screen_w - 174);
        lv_label_set_long_mode(ui_audio_status_label, LV_LABEL_LONG_DOT);
        lv_obj_align(ui_audio_status_label, LV_ALIGN_TOP_LEFT, 158, 94);

        ui_audio_time_label = ui_label(ui_root, "0:00", 32, UI_TEXT);
        lv_obj_align(ui_audio_time_label, LV_ALIGN_TOP_LEFT, 158, 114);
        ui_audio_total_label = ui_label(ui_root, "/ 0:00", 14, UI_TEXT_DIM);
        lv_obj_align(ui_audio_total_label, LV_ALIGN_TOP_LEFT, 158, 152);

        const int y = 172;
        ui_audio_prev_button = ui_icon_button(ui_root, &side_dsc[SIDE_PREV], transport_blob[TRANSPORT_PREV],
                                              UI_TRANSPORT_ICON_EDGE, 46, false);
        ui_audio_play_button = ui_icon_button(ui_root, &ui_audio_play_icon_dsc, transport_blob[TRANSPORT_PLAY],
                                              UI_TRANSPORT_ICON_EDGE, 46, true);
        ui_audio_next_button = ui_icon_button(ui_root, &side_dsc[SIDE_NEXT], transport_blob[TRANSPORT_NEXT],
                                              UI_TRANSPORT_ICON_EDGE, 46, false);
        lv_obj_align(ui_audio_prev_button, LV_ALIGN_TOP_LEFT, 158, y);
        lv_obj_align(ui_audio_play_button, LV_ALIGN_TOP_LEFT, 208, y);
        lv_obj_align(ui_audio_next_button, LV_ALIGN_TOP_LEFT, 258, y);
        ui_audio_play_icon = lv_obj_get_child(ui_audio_play_button, 0);

        /* Volume sits on its own frosted tray under the disc + meta. */
        lv_obj_t *vol_tray = lv_obj_create(ui_root);
        lv_obj_remove_style_all(vol_tray);
        lv_obj_set_size(vol_tray, ui_screen_w - 16, 28);
        lv_obj_align(vol_tray, LV_ALIGN_TOP_LEFT, 8, 210);
        lv_obj_set_style_radius(vol_tray, 14, 0);
        lv_obj_set_style_bg_color(vol_tray, lv_color_hex(UI_PANEL), 0);
        lv_obj_set_style_bg_opa(vol_tray, LV_OPA_65, 0);
        lv_obj_set_style_border_color(vol_tray, lv_color_hex(UI_HAIRLINE), 0);
        lv_obj_set_style_border_opa(vol_tray, LV_OPA_10, 0);
        lv_obj_set_style_border_width(vol_tray, 1, 0);
        lv_obj_clear_flag(vol_tray, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *volume = lv_slider_create(vol_tray);
        lv_obj_set_size(volume, ui_screen_w - 100, 10);
        lv_obj_align(volume, LV_ALIGN_LEFT_MID, 8, 0);
        slider_style(volume, 10);
        ui_audio_volume_label = ui_label(vol_tray, "", 14, UI_TEXT_DIM);
        lv_obj_align(ui_audio_volume_label, LV_ALIGN_RIGHT_MID, -8, 0);
        ui_entrance(vol_tray, 0, 150);
        lv_obj_add_event_cb(volume, slider_event, LV_EVENT_VALUE_CHANGED, NULL);
    }

    lv_obj_add_event_cb(ui_audio_prev_button, transport_event, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    lv_obj_add_event_cb(ui_audio_play_button, transport_event, LV_EVENT_CLICKED, (void *)(intptr_t)0);
    lv_obj_add_event_cb(ui_audio_next_button, transport_event, LV_EVENT_CLICKED, (void *)(intptr_t)1);
    ui_entrance(ui_audio_prev_button, 8, 120);
    ui_entrance(ui_audio_play_button, 8, 100);
    ui_entrance(ui_audio_next_button, 8, 140);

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

/* Copy a published title into the UI's own buffer and bind that copy. The media
   task keeps redrawing its title buffers, so binding them directly means the
   panel can fetch pixels that are being overwritten. The copy's own width and
   height are used for the bind, never a newer request for the box. Returns true
   only when a new id reached the screen. A failed copy leaves the previous title
   alone and leaves *shown_id untouched, so the next refresh tries again instead
   of remembering an id whose pixels never made it. */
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

/* Dim a transport glyph by hand: LVGL does not push LV_STATE_DISABLED down to a
   child, so the button's own disabled style would leave the icon at full
   brightness. */
static void dim_icon(lv_obj_t *button, bool disabled)
{
    lv_obj_t *icon = button ? lv_obj_get_child(button, 0) : NULL;
    if (icon) lv_obj_set_style_opa(icon, disabled ? LV_OPA_40 : LV_OPA_COVER, 0);
}

static void refresh_transport(const media_audio_info_t *info)
{
    const bool playing = info->state == 1;
    if (info->state != ui_audio_shown_state) {
        ui_audio_shown_state = info->state;
        ui_bind_rgb565a8(&ui_audio_play_icon_dsc, transport_blob[playing ? TRANSPORT_PAUSE : TRANSPORT_PLAY],
                         UI_TRANSPORT_ICON_EDGE, UI_TRANSPORT_ICON_EDGE);
        if (ui_audio_play_icon) lv_image_set_src(ui_audio_play_icon, &ui_audio_play_icon_dsc);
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
    dim_icon(ui_audio_prev_button, idle);
    dim_icon(ui_audio_play_button, idle);
    dim_icon(ui_audio_next_button, idle);
}

static void refresh_title(const media_audio_info_t *info)
{
    const bool text_title = ascii_name(info->title);
    /* Landscape only: a 32 px bitmap title and the status line cannot both sit
       between the header and the clock. Portrait has no status line at all. */
    if (ui_audio_status_label) {
        if (text_title) lv_obj_remove_flag(ui_audio_status_label, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(ui_audio_status_label, LV_OBJ_FLAG_HIDDEN);
    }
    if (text_title) {
        /* The proportional path: no pixel copy, no rebind, and the label is
           hidden again the moment a CJK name arrives. */
        ui_set_text(ui_audio_title_label, info->title);
        lv_obj_remove_flag(ui_audio_title_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ui_audio_title_image, LV_OBJ_FLAG_HIDDEN);
        /* Forget the pixel id so switching back to a bitmap name rebinds even
           when the media task has not published a new one since. */
        ui_audio_shown_title = -1;
        return;
    }
    lv_obj_add_flag(ui_audio_title_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(ui_audio_title_image, LV_OBJ_FLAG_HIDDEN);
    /* lv_obj_align() is re-applied by the layout pass when the image is resized
       with the new title, so the two paths need no re-alignment here. */
    show_title(ui_audio_title_image, &ui_audio_title_dsc, ui_audio_title_buf, UI_TITLE_BUF_W,
               UI_AUDIO_TITLE_BUF_H, media_audio_title_copy, &ui_audio_shown_title);
}

static void refresh_audio(const media_audio_info_t *info)
{
    const bool portrait = ui_screen_h > ui_screen_w;
    char now[12], total[12], line[32];
    format_clock(now, sizeof(now), info->position_ms);
    format_clock(total, sizeof(total), info->duration_ms);
    if (portrait) {
        snprintf(line, sizeof(line), "%s / %s", now, total);
        ui_set_text(ui_audio_time_label, line);
    } else {
        ui_set_text(ui_audio_time_label, now);
        snprintf(line, sizeof(line), "/ %s", total);
        ui_set_text(ui_audio_total_label, line);
    }
    if (ui_audio_status_label) ui_set_text(ui_audio_status_label, info->detail);

    /* The ring is the track position. A duration of zero is a stream the decoder
       has not measured yet: leave the ring where it is instead of parking it at
       the start on every 200 ms pass. */
    if (ui_audio_progress && info->duration_ms > 0) {
        int percent = (int)((int64_t)info->position_ms * 100 / info->duration_ms);
        if (percent < 0) percent = 0;
        if (percent > 100) percent = 100;
        if (lv_arc_get_value(ui_audio_progress) != percent) lv_arc_set_value(ui_audio_progress, percent);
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
        /* A picture decode takes seconds on a card-sized image, so say so instead
           of leaving the status line on the previous file: a screen that looks
           frozen is what makes people press Next, and every press aborts the
           decode that was about to finish. */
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
            show_title(ui_gallery_title_image, &ui_gallery_title_dsc, ui_view_title_buf, UI_TITLE_BUF_W,
                       UI_VIEW_TITLE_BUF_H, media_view_title_copy, &ui_gallery_shown_title);
        }
    }
}
