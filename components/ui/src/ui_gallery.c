#include "ui_priv.h"

#include "esp_log.h"

static const char *TAG = "box3_menu";

/* Editorial Gallery: ink-well figure, caption, hairline tool strip — not a 4-tile dock. */
#define G_MARGIN UI_MARGIN
#define G_TOP (UI_HEADER_H + 6)
#define G_TOOL_H 34
#define G_CAP_GAP 6

static int gallery_box_w(void) { return ui_screen_w - 2 * G_MARGIN; }

static int gallery_box_h(void)
{
    const int bottom = G_MARGIN + G_TOOL_H + G_CAP_GAP + 18;
    return ui_screen_h - G_TOP - bottom;
}

void ui_gallery_apply_scale(void)
{
    if (!ui_gallery_image || ui_gallery_image_dsc.header.w == 0 || ui_gallery_image_dsc.header.h == 0) return;
    const int area_w = gallery_box_w();
    const int area_h = gallery_box_h();
    uint32_t scale = 256;
    if (media_view_get() == MEDIA_VIEW_PICTURE) {
        const uint32_t sx = (uint32_t)area_w * 256U / ui_gallery_image_dsc.header.w;
        const uint32_t sy = (uint32_t)area_h * 256U / ui_gallery_image_dsc.header.h;
        const uint32_t fit = sx < sy ? sx : sy;
        scale = ui_gallery_zoom ? fit * 384U / 256U : fit;
    }
    lv_image_set_scale(ui_gallery_image, scale);
    lv_obj_align(ui_gallery_image, LV_ALIGN_CENTER, 0, 0);
}

static void zoom_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    media_view_t mode = media_view_get();
    if (mode == MEDIA_VIEW_TEXT) {
        media_view_page(1);
        return;
    }
    if (mode == MEDIA_VIEW_VIDEO) {
        media_view_play_toggle();
        return;
    }
    ui_gallery_zoom = !ui_gallery_zoom;
    ui_button_set_text(ui_gallery_zoom_button, ui_gallery_zoom ? "Fit" : "Zoom");
    ui_gallery_apply_scale();
}

static void info_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    ui_gallery_info = !ui_gallery_info;
    if (ui_gallery_info_label) {
        if (ui_gallery_info) lv_obj_clear_flag(ui_gallery_info_label, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(ui_gallery_info_label, LV_OBJ_FLAG_HIDDEN);
    }
    ESP_LOGI(TAG, "Gallery attribution: %s", ui_gallery_info ? "shown" : "hidden");
}

static void step_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    media_view_step((int)(intptr_t)lv_event_get_user_data(event));
}

static void mode_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    media_view_cycle();
    ui_gallery_button_mode = -1;
    ui_gallery_apply_scale();
}

void ui_create_gallery(void)
{
    ui_page_header("Gallery");

    const int box_w = gallery_box_w();
    const int box_h = gallery_box_h();
    const bool portrait = ui_screen_h > ui_screen_w;

    /* Mode as small masthead chip — editorial issue label. */
    ui_gallery_mode_button = ui_button_primary(ui_root, "Pics", 52, 26);
    lv_obj_align(ui_gallery_mode_button, LV_ALIGN_TOP_RIGHT, -G_MARGIN, 14);
    lv_obj_add_event_cb(ui_gallery_mode_button, mode_event, LV_EVENT_CLICKED, NULL);

    ui_bind_rgb565(&ui_gallery_image_dsc,
                   (const uint16_t *)(portrait ? _binary_school_240x320_rgb565_start : _binary_school_320x240_rgb565_start),
                   portrait ? BOARD_LCD_NATIVE_WIDTH : BOARD_LCD_WIDTH,
                   portrait ? BOARD_LCD_NATIVE_HEIGHT : BOARD_LCD_HEIGHT);

    lv_obj_t *box = lv_obj_create(ui_root);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, box_w, box_h);
    lv_obj_set_pos(box, G_MARGIN, G_TOP);
    lv_obj_set_style_radius(box, UI_CARD_RADIUS, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x2A2620), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_style_border_color(box, lv_color_hex(UI_HAIRLINE), 0);
    lv_obj_set_style_border_opa(box, LV_OPA_COVER, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    ui_gallery_image = lv_image_create(box);
    lv_image_set_src(ui_gallery_image, &ui_gallery_image_dsc);
    lv_obj_set_size(ui_gallery_image, ui_gallery_image_dsc.header.w, ui_gallery_image_dsc.header.h);
    ui_gallery_apply_scale();

    ui_gallery_title_image = lv_image_create(ui_root);
    lv_obj_align(ui_gallery_title_image, LV_ALIGN_TOP_LEFT, G_MARGIN, G_TOP);

    /* Figure caption — magazine under-plate. */
    ui_gallery_status = ui_label(ui_root, "Opening SD...", 14, UI_TEXT_MUTED);
    lv_obj_align(ui_gallery_status, LV_ALIGN_BOTTOM_LEFT, G_MARGIN,
                 -(G_MARGIN + G_TOOL_H + G_CAP_GAP));

    ui_gallery_info_label = ui_label(ui_root, "Homunculus · CC BY 3.0", 14, UI_TEXT_MUTED);
    lv_obj_align(ui_gallery_info_label, LV_ALIGN_BOTTOM_RIGHT, -G_MARGIN,
                 -(G_MARGIN + G_TOOL_H + G_CAP_GAP));
    if (!ui_gallery_info) lv_obj_add_flag(ui_gallery_info_label, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *rule = ui_hairline(ui_root, box_w);
    lv_obj_set_pos(rule, G_MARGIN, ui_screen_h - G_MARGIN - G_TOOL_H - 4);

    /* Asymmetric tools: Prev/Next dominate; Zoom primary; Info quiet. */
    const int y = ui_screen_h - G_MARGIN - G_TOOL_H;
    ui_gallery_prev_button = ui_button(ui_root, "Prev", 56, G_TOOL_H);
    ui_gallery_next_button = ui_button(ui_root, "Next", 56, G_TOOL_H);
    ui_gallery_zoom_button = ui_button_primary(ui_root, ui_gallery_zoom ? "Fit" : "Zoom", 56, G_TOOL_H);
    lv_obj_t *info = ui_button(ui_root, "Info", 48, G_TOOL_H);

    lv_obj_set_pos(ui_gallery_prev_button, G_MARGIN, y);
    lv_obj_set_pos(ui_gallery_next_button, G_MARGIN + 60, y);
    lv_obj_align(ui_gallery_zoom_button, LV_ALIGN_BOTTOM_RIGHT, -(G_MARGIN + 52), -G_MARGIN);
    lv_obj_align(info, LV_ALIGN_BOTTOM_RIGHT, -G_MARGIN, -G_MARGIN);

    lv_obj_add_event_cb(ui_gallery_prev_button, step_event, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    lv_obj_add_event_cb(ui_gallery_next_button, step_event, LV_EVENT_CLICKED, (void *)(intptr_t)1);
    lv_obj_add_event_cb(ui_gallery_zoom_button, zoom_event, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(info, info_event, LV_EVENT_CLICKED, NULL);

    ui_entrance(box, 0, 40);
    ui_entrance(ui_gallery_mode_button, 0, 50);
    ui_entrance(ui_gallery_status, 0, 70);
    ui_entrance(ui_gallery_prev_button, 0, 90);
    ui_entrance(ui_gallery_next_button, 0, 100);
    ui_entrance(ui_gallery_zoom_button, 0, 110);
    ui_entrance(info, 0, 120);

    ui_gallery_shown_frame = -1;
    ui_gallery_shown_title = -1;
    ui_gallery_button_mode = -1;
    media_view_request(box_w, box_h);
}
