#include "ui_priv.h"

#include <string.h>

#include "esp_log.h"

static const char *TAG = "box3_menu";

lv_obj_t *ui_label(lv_obj_t *parent, const char *text, uint32_t size, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(label, size >= 28 ? &lv_font_montserrat_32 : &lv_font_montserrat_14, 0);
    return label;
}

void ui_button_set_text(lv_obj_t *button, const char *text)
{
    if (!button) return;
    lv_obj_t *label = lv_obj_get_child(button, 0);
    if (label) lv_label_set_text(label, text);
}

lv_obj_t *ui_button(lv_obj_t *parent, const char *text, int width, int height)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, width, height);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(button, 12, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(UI_PANEL), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_text_color(button, lv_color_hex(UI_TEXT), 0);
    lv_obj_t *label = ui_label(button, text, 14, UI_TEXT);
    lv_obj_center(label);
    return button;
}

static void back_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    ui_page = PAGE_MENU;
    ESP_LOGI(TAG, "Return to menu");
    ui_rebuild_requested = true;
}

void ui_page_header(const char *title)
{
    lv_obj_t *back = ui_button(ui_root, "<", 44, 42);
    lv_obj_align(back, LV_ALIGN_TOP_LEFT, 8, 6);
    lv_obj_add_event_cb(back, back_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *heading = ui_label(ui_root, title, 20, UI_TEXT);
    lv_obj_align(heading, LV_ALIGN_TOP_LEFT, 60, 16);
}

void ui_bind_rgb565(lv_image_dsc_t *desc, const uint16_t *pixels, int width, int height)
{
    /* Clear the descriptor first so reserved/padding fields are never stale. */
    memset(desc, 0, sizeof(*desc));
    desc->header.magic = LV_IMAGE_HEADER_MAGIC;
    desc->header.cf = LV_COLOR_FORMAT_RGB565;
    desc->header.flags = 0;
    desc->header.w = (uint32_t)width;
    desc->header.h = (uint32_t)height;
    desc->header.stride = (uint32_t)width * 2;
    desc->data_size = (uint32_t)width * height * 2;
    desc->data = (const uint8_t *)pixels;
}
