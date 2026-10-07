#include "ui_priv.h"

#include "esp_log.h"

static const char *TAG = "box3_menu";

/* Picture box and vertical placement. The box keeps 24 px of side margin; the
   height also clears the two 16 px text rows anchored to the bottom (status
   occupies 50..66 px above the bottom edge, Info 68..84) plus 2 px of
   clearance, and leaves 2 px under the header (its buttons end at y=48).
   Landscape: 296x104 box, centre y = 240/2 - 18 = 102, top 50, bottom 154,
   Info top 156. Portrait: 216x184 box, centre y = 320/2 - 18 = 142, top 50,
   bottom 234, Info top 236. */
#define GALLERY_BOX_W (ui_screen_w - 24)
#define GALLERY_BOX_H (ui_screen_h - 136)
#define GALLERY_IMAGE_OFF_Y (-18)

void ui_gallery_apply_scale(void)
{
    if (!ui_gallery_image || ui_gallery_image_dsc.header.w == 0 || ui_gallery_image_dsc.header.h == 0) return;
    const int area_w = GALLERY_BOX_W;
    const int area_h = GALLERY_BOX_H;
    uint32_t scale = 256;
    if (media_view_get() == MEDIA_VIEW_PICTURE) {
        const uint32_t sx = (uint32_t)area_w * 256U / ui_gallery_image_dsc.header.w;
        const uint32_t sy = (uint32_t)area_h * 256U / ui_gallery_image_dsc.header.h;
        /* Zoom is 1.5x the fit ratio of whatever is bound, not 1.5x the size of
           the placeholder: the old constant 384 pushed an already fitted SD
           picture to 480 px wide and under the header and the status rows. The
           box clips the overflow, so the ratio can stay a pure viewport fit. */
        const uint32_t fit = sx < sy ? sx : sy;
        scale = ui_gallery_zoom ? fit * 384U / 256U : fit;
    }
    lv_image_set_scale(ui_gallery_image, scale);
    /* The image sits in the clip box; the box carries the vertical offset. */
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
    /* The next mode may not want the Pics zoom scale, so drop it right away
       instead of leaving it applied until the first frame is rebound. */
    ui_gallery_apply_scale();
}

void ui_create_gallery(void)
{
    ui_page_header("Gallery");
    ui_gallery_mode_button = ui_button_primary(ui_root, "Pics", 76, 40);
    lv_obj_align(ui_gallery_mode_button, LV_ALIGN_TOP_RIGHT, -8, 7);
    lv_obj_add_event_cb(ui_gallery_mode_button, mode_event, LV_EVENT_CLICKED, NULL);
    const bool portrait = ui_screen_h > ui_screen_w;
    ui_bind_rgb565(&ui_gallery_image_dsc,
                   (const uint16_t *)(portrait ? _binary_school_240x320_rgb565_start : _binary_school_320x240_rgb565_start),
                   portrait ? BOARD_LCD_NATIVE_WIDTH : BOARD_LCD_WIDTH,
                   portrait ? BOARD_LCD_NATIVE_HEIGHT : BOARD_LCD_HEIGHT);
    /* The clip box: a child's drawing area is truncated to the parent's coords,
       not to the parent's extended draw size, unless the parent opts into
       overflow (lv_refr.c), so a Zoomed image stops at the box instead of
       covering the header and the two bottom rows. The theme's card style
       (background, border, padding) would both show through and shift the
       centring, so it is stripped, then dressed as the viewer frame: a dark
       inset with a hairline border behind the picture. Created here and only
       here: ui_gallery_apply_scale() runs again on every zoom toggle and frame
       rebind and must not rebuild it. */
    lv_obj_t *box = lv_obj_create(ui_root);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, GALLERY_BOX_W, GALLERY_BOX_H);
    lv_obj_align(box, LV_ALIGN_CENTER, 0, GALLERY_IMAGE_OFF_Y);
    lv_obj_set_style_radius(box, UI_CARD_RADIUS, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(UI_PANEL_DEEP), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_80, 0);
    lv_obj_set_style_border_color(box, lv_color_hex(UI_HAIRLINE), 0);
    lv_obj_set_style_border_opa(box, LV_OPA_12, 0);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_style_outline_width(box, 1, 0);
    lv_obj_set_style_outline_color(box, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_outline_opa(box, LV_OPA_25, 0);
    lv_obj_set_style_outline_pad(box, 0, 0);
    lv_obj_set_style_shadow_width(box, 18, 0);
    lv_obj_set_style_shadow_color(box, lv_color_hex(UI_SHADOW), 0);
    lv_obj_set_style_shadow_opa(box, LV_OPA_25, 0);
    lv_obj_set_style_shadow_ofs_y(box, 4, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_background(box);
    ui_gallery_image = lv_image_create(box);
    lv_image_set_src(ui_gallery_image, &ui_gallery_image_dsc);
    lv_obj_set_size(ui_gallery_image, ui_gallery_image_dsc.header.w, ui_gallery_image_dsc.header.h);
    ui_gallery_apply_scale();
    ui_gallery_title_image = lv_image_create(ui_root);
    lv_obj_align(ui_gallery_title_image, LV_ALIGN_TOP_LEFT, 8, 50);
    ui_gallery_status = ui_label(ui_root, "Opening SD...", 14, UI_TEXT_DIM);
    lv_obj_align(ui_gallery_status, LV_ALIGN_BOTTOM_MID, 0, -50);
    ui_gallery_info_label = ui_label(ui_root, "Homunculus | CC BY 3.0", 14, UI_TEXT_MUTED);
    lv_obj_align(ui_gallery_info_label, LV_ALIGN_BOTTOM_MID, 0, -68);
    if (!ui_gallery_info) lv_obj_add_flag(ui_gallery_info_label, LV_OBJ_FLAG_HIDDEN);
    /* Frosted dock under the viewer: keeps the four controls on one glass strip. */
    lv_obj_t *dock = lv_obj_create(ui_root);
    lv_obj_remove_style_all(dock);
    lv_obj_set_size(dock, ui_screen_w - 12, 48);
    lv_obj_align(dock, LV_ALIGN_BOTTOM_MID, 0, -2);
    lv_obj_set_style_radius(dock, 16, 0);
    lv_obj_set_style_bg_color(dock, lv_color_hex(UI_PANEL), 0);
    lv_obj_set_style_bg_opa(dock, LV_OPA_70, 0);
    lv_obj_set_style_border_color(dock, lv_color_hex(UI_HAIRLINE), 0);
    lv_obj_set_style_border_opa(dock, LV_OPA_10, 0);
    lv_obj_set_style_border_width(dock, 1, 0);
    lv_obj_clear_flag(dock, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    ui_gallery_prev_button = ui_button(dock, "Prev", 52, 36);
    ui_gallery_next_button = ui_button(dock, "Next", 52, 36);
    ui_gallery_zoom_button = ui_button(dock, ui_gallery_zoom ? "Fit" : "Zoom", 58, 36);
    lv_obj_t *info = ui_button(dock, "Info", 52, 36);
    lv_obj_align(ui_gallery_prev_button, LV_ALIGN_LEFT_MID, 6, 0);
    lv_obj_align(ui_gallery_next_button, LV_ALIGN_LEFT_MID, 62, 0);
    lv_obj_align(ui_gallery_zoom_button, LV_ALIGN_RIGHT_MID, -62, 0);
    lv_obj_align(info, LV_ALIGN_RIGHT_MID, -6, 0);
    lv_obj_add_event_cb(ui_gallery_prev_button, step_event, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    lv_obj_add_event_cb(ui_gallery_next_button, step_event, LV_EVENT_CLICKED, (void *)(intptr_t)1);
    lv_obj_add_event_cb(ui_gallery_zoom_button, zoom_event, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(info, info_event, LV_EVENT_CLICKED, NULL);
    ui_entrance(box, 10, 60);
    ui_entrance(ui_gallery_mode_button, 0, 90);
    ui_entrance(dock, 8, 110);
    ui_entrance(ui_gallery_prev_button, 8, 130);
    ui_entrance(ui_gallery_next_button, 8, 150);
    ui_entrance(ui_gallery_zoom_button, 8, 170);
    ui_entrance(info, 8, 190);
    ui_gallery_shown_frame = -1;
    ui_gallery_shown_title = -1;
    ui_gallery_button_mode = -1;
    media_view_request(GALLERY_BOX_W, GALLERY_BOX_H);
}
