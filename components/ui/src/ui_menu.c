#include "ui_priv.h"

#include "esp_log.h"

static const char *TAG = "box3_menu";

/* Explicit index -> page table, so the click handlers and the button layout
   cannot drift apart. */
static const ui_page_t menu_pages[4] = {PAGE_HOME, PAGE_GALLERY, PAGE_AUDIO, PAGE_SETTINGS};
_Static_assert(sizeof(menu_pages) / sizeof(menu_pages[0]) == sizeof(ui_menu_buttons) / sizeof(ui_menu_buttons[0]),
               "menu_pages must match the button count");

/* One image per button. The art is an iOS-style app tile -- gradient, squircle,
   white Material Symbols glyph and a baked drop shadow -- composited by
   assets/icons/make_icons.py into 66x66 RGB565A8 blobs and embedded through
   EMBED_FILES. The picture *is* the button: ui_create_menu() keeps the button
   itself transparent, where it used to be a dark translucent card around an
   LVGL symbol glyph. The descriptors are static because lv_image_set_src()
   keeps the pointer. */
static const uint8_t *const menu_icon_blobs[4] = {
    _binary_icon_home_rgb565a8_start,
    _binary_icon_gallery_rgb565a8_start,
    _binary_icon_audio_rgb565a8_start,
    _binary_icon_settings_rgb565a8_start,
};
static lv_image_dsc_t menu_icon_dsc[4];

/* Icon tiles stay transparent; press dims slightly (no transform — host LVGL). */
static const lv_style_prop_t menu_press_props[] = {LV_STYLE_OPA, LV_STYLE_PROP_INV};
static lv_style_transition_dsc_t menu_press_transition = {menu_press_props, NULL, lv_anim_path_ease_out, 120, 0};

static void menu_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    const int index = (int)(intptr_t)lv_event_get_user_data(event);
    ui_menu_focus = index;
    ui_page = menu_pages[index];
    ESP_LOGI(TAG, "Open page %d", index + 1);
    ui_rebuild_requested = true;
}

void ui_menu_focus_apply(void)
{
    if (ui_page != PAGE_MENU) return;
    if (ui_menu_focus < 0) ui_menu_focus = 0;
    if (ui_menu_focus > 3) ui_menu_focus = 3;
    for (int i = 0; i < 4; ++i) {
        lv_obj_t *btn = ui_menu_buttons[i];
        if (!btn) continue;
        if (i == ui_menu_focus) {
            /* Subtle accent ring on the focused icon tile (keys K1/K2). */
            lv_obj_set_style_outline_width(btn, 2, 0);
            lv_obj_set_style_outline_color(btn, lv_color_hex(UI_ACCENT), 0);
            lv_obj_set_style_outline_opa(btn, LV_OPA_COVER, 0);
            lv_obj_set_style_outline_pad(btn, 3, 0);
        } else {
            lv_obj_set_style_outline_width(btn, 0, 0);
        }
    }
}

void ui_create_menu(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen, lv_color_hex(UI_MENU_FALLBACK), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_dir(screen, LV_GRAD_DIR_NONE, 0);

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
    lv_obj_set_style_bg_color(wash, lv_color_hex(UI_MENU_WASH), 0);
    lv_obj_set_style_bg_opa(wash, LV_OPA_20, 0);
    lv_obj_clear_flag(wash, LV_OBJ_FLAG_CLICKABLE);

    static const int x_offsets[4] = {-111, -37, 37, 111};
    const bool portrait = ui_screen_h > ui_screen_w;
    lv_obj_t *parent = screen;
    if (portrait) {
        lv_obj_t *dock = lv_obj_create(screen);
        lv_obj_set_size(dock, 196, 160);
        lv_obj_align(dock, LV_ALIGN_BOTTOM_MID, 0, -8);
        lv_obj_set_style_radius(dock, 24, 0);
        lv_obj_set_style_bg_color(dock, lv_color_hex(UI_MENU_DOCK_BG), 0);
        lv_obj_set_style_bg_opa(dock, LV_OPA_40, 0);
        lv_obj_set_style_border_color(dock, lv_color_hex(UI_MENU_DOCK_BORDER), 0);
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
        lv_obj_set_size(button, portrait ? 74 : 66, portrait ? 74 : 66);
        if (portrait) lv_obj_align(button, LV_ALIGN_CENTER, (i % 2 ? 41 : -41), (i / 2 ? 38 : -38));
        else lv_obj_align(button, LV_ALIGN_BOTTOM_MID, x_offsets[i], -12);
        /* The button is the touch target only: background, border and shadow all
           stay off so the tile picture is the entire visual. */
        lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(button, 0, 0);
        lv_obj_set_style_shadow_width(button, 0, 0);
        lv_obj_set_style_pad_all(button, 0, 0);
        lv_obj_set_style_outline_width(button, 0, 0);
        lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_opa(button, LV_OPA_70, LV_STATE_PRESSED);
        lv_obj_set_style_transition(button, &menu_press_transition, LV_STATE_PRESSED);
        lv_obj_set_style_transition(button, &menu_press_transition, LV_STATE_DEFAULT);
        lv_obj_add_event_cb(button, menu_event, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        /* lv_image is not clickable by default, so taps still reach the button. */
        ui_bind_rgb565a8(&menu_icon_dsc[i], menu_icon_blobs[i], UI_ICON_EDGE, UI_ICON_EDGE);
        lv_obj_t *icon = lv_image_create(button);
        ui_menu_icons[i] = icon;
        lv_image_set_src(icon, &menu_icon_dsc[i]);
        lv_obj_center(icon);
        ui_entrance(button, 8, 40 + i * 55);
    }
    ui_menu_focus_apply();
}
