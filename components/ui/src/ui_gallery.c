#include "ui_priv.h"

#include <stdio.h>

#include "esp_log.h"

static const char *TAG = "box3_menu";

/* Fullscreen gallery: image fills the screen; K0/K1/K2 own navigation/zoom.
   No touch transport bar. */

static int gallery_box_w(void) { return ui_screen_w; }
static int gallery_box_h(void) { return ui_screen_h; }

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

void ui_create_gallery(void)
{
    const int box_w = gallery_box_w();
    const int box_h = gallery_box_h();
    const bool portrait = ui_screen_h > ui_screen_w;

    /* Black stage — no header, no tool strip. */
    lv_obj_set_style_bg_color(ui_root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_grad_dir(ui_root, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_bg_opa(ui_root, LV_OPA_COVER, 0);

    ui_bind_rgb565(&ui_gallery_image_dsc,
                   (const uint16_t *)(portrait ? _binary_school_240x320_rgb565_start : _binary_school_320x240_rgb565_start),
                   portrait ? BOARD_LCD_NATIVE_WIDTH : BOARD_LCD_WIDTH,
                   portrait ? BOARD_LCD_NATIVE_HEIGHT : BOARD_LCD_HEIGHT);

    ui_gallery_image = lv_image_create(ui_root);
    lv_image_set_src(ui_gallery_image, &ui_gallery_image_dsc);
    lv_obj_set_size(ui_gallery_image, ui_gallery_image_dsc.header.w, ui_gallery_image_dsc.header.h);
    ui_gallery_apply_scale();

    /* Tiny counter overlay only — no Prev/Next/Zoom/Info touch chrome. */
    ui_gallery_status = ui_label(ui_root, "", 14, 0xEEEEEE);
    lv_obj_set_style_bg_color(ui_gallery_status, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(ui_gallery_status, LV_OPA_50, 0);
    lv_obj_set_style_pad_hor(ui_gallery_status, 6, 0);
    lv_obj_set_style_pad_ver(ui_gallery_status, 2, 0);
    lv_obj_set_style_radius(ui_gallery_status, 4, 0);
    lv_obj_align(ui_gallery_status, LV_ALIGN_BOTTOM_MID, 0, -6);

    ui_gallery_info_label = NULL;
    ui_gallery_zoom_button = NULL;
    ui_gallery_mode_button = NULL;
    ui_gallery_prev_button = NULL;
    ui_gallery_next_button = NULL;
    ui_gallery_title_image = NULL;

    ui_gallery_shown_frame = -1;
    ui_gallery_shown_title = -1;
    ui_gallery_button_mode = -1;
    media_view_request(box_w, box_h);
    ESP_LOGI(TAG, "Gallery fullscreen (keys: K1/K2 step, long zoom; K0 back)");
}
