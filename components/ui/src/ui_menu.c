#include "ui_priv.h"

#include "esp_log.h"

static const char *TAG = "box3_menu";

/* Explicit index -> page table, so the click handlers and the button layout
   cannot drift apart. */
static const ui_page_t menu_pages[4] = {PAGE_HOME, PAGE_GALLERY, PAGE_AUDIO, PAGE_SETTINGS};
_Static_assert(sizeof(menu_pages) / sizeof(menu_pages[0]) == sizeof(ui_menu_buttons) / sizeof(ui_menu_buttons[0]),
               "menu_pages must match the button count");

static void refresh_styles(void)
{
    for (int i = 0; i < 4; ++i) {
        lv_obj_set_style_bg_color(ui_menu_buttons[i], lv_color_hex(0x101d35), 0);
        lv_obj_set_style_bg_opa(ui_menu_buttons[i], LV_OPA_80, 0);
        lv_obj_set_style_border_color(ui_menu_buttons[i], lv_color_hex(ui_accent_cyan ? 0x56bdb8 : 0xe8a9c0), 0);
        lv_obj_set_style_border_width(ui_menu_buttons[i], 1, 0);
        lv_obj_set_style_text_color(ui_menu_icons[i], lv_color_hex(0xffffff), 0);
    }
}

static void menu_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    const int index = (int)(intptr_t)lv_event_get_user_data(event);
    ui_page = menu_pages[index];
    ESP_LOGI(TAG, "Open page %d", index + 1);
    ui_rebuild_requested = true;
}

void ui_create_menu(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x263b58), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

    static lv_image_dsc_t background;
    ui_bind_rgb565(&background,
                   (const uint16_t *)(ui_screen_w == BOARD_LCD_WIDTH ? _binary_school_320x240_rgb565_start
                                                                     : _binary_school_240x320_rgb565_start),
                   ui_screen_w, ui_screen_h);
    lv_obj_t *image = lv_image_create(screen);
    lv_image_set_src(image, &background);
    lv_obj_set_size(image, ui_screen_w, ui_screen_h);
    lv_obj_align(image, LV_ALIGN_CENTER, 0, 0);
    lv_obj_move_background(image);

    lv_obj_t *wash = lv_obj_create(screen);
    lv_obj_remove_style_all(wash);
    lv_obj_set_size(wash, ui_screen_w, ui_screen_h);
    lv_obj_set_style_bg_color(wash, lv_color_hex(0x10203b), 0);
    lv_obj_set_style_bg_opa(wash, LV_OPA_20, 0);
    lv_obj_clear_flag(wash, LV_OBJ_FLAG_CLICKABLE);

    static const char *symbols[4] = {LV_SYMBOL_HOME, LV_SYMBOL_IMAGE, LV_SYMBOL_AUDIO, LV_SYMBOL_SETTINGS};
    static const int x_offsets[4] = {-111, -37, 37, 111};
    const bool portrait = ui_screen_h > ui_screen_w;
    lv_obj_t *parent = screen;
    if (portrait) {
        lv_obj_t *dock = lv_obj_create(screen);
        lv_obj_set_size(dock, 196, 160);
        lv_obj_align(dock, LV_ALIGN_BOTTOM_MID, 0, -8);
        lv_obj_set_style_radius(dock, 24, 0);
        lv_obj_set_style_bg_color(dock, lv_color_hex(0x101d35), 0);
        lv_obj_set_style_bg_opa(dock, LV_OPA_40, 0);
        lv_obj_set_style_border_color(dock, lv_color_hex(0xf5c1d5), 0);
        lv_obj_set_style_border_opa(dock, LV_OPA_40, 0);
        lv_obj_set_style_border_width(dock, 1, 0);
        lv_obj_set_style_pad_all(dock, 0, 0);
        lv_obj_clear_flag(dock, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(dock, LV_OBJ_FLAG_SCROLLABLE);
        parent = dock;
    }
    for (int i = 0; i < 4; ++i) {
        lv_obj_t *button = lv_button_create(parent);
        ui_menu_buttons[i] = button;
        lv_obj_set_size(button, portrait ? 64 : 56, portrait ? 64 : 56);
        if (portrait) lv_obj_align(button, LV_ALIGN_CENTER, (i % 2 ? 41 : -41), (i / 2 ? 38 : -38));
        else lv_obj_align(button, LV_ALIGN_BOTTOM_MID, x_offsets[i], -12);
        lv_obj_set_style_radius(button, 18, 0);
        lv_obj_set_style_pad_all(button, 0, 0);
        lv_obj_set_style_bg_opa(button, LV_OPA_80, 0);
        lv_obj_set_style_border_width(button, 1, 0);
        lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_shadow_width(button, 12, 0);
        lv_obj_set_style_shadow_opa(button, LV_OPA_40, 0);
        lv_obj_add_event_cb(button, menu_event, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *icon = lv_label_create(button);
        ui_menu_icons[i] = icon;
        lv_label_set_text(icon, symbols[i]);
        lv_obj_set_style_text_font(icon, &lv_font_montserrat_32, 0);
        lv_obj_center(icon);
    }
    refresh_styles();
}
