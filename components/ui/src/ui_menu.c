#include "ui_priv.h"

#include "esp_log.h"

static const char *TAG = "box3_menu";

static const ui_page_t menu_pages[4] = {PAGE_HOME, PAGE_GALLERY, PAGE_AUDIO, PAGE_SETTINGS};
_Static_assert(sizeof(menu_pages) / sizeof(menu_pages[0]) == sizeof(ui_menu_buttons) / sizeof(ui_menu_buttons[0]),
               "menu_pages must match the button count");

static const char *const menu_labels[4] = {"Home", "Gallery", "Audio", "Settings"};

static const uint8_t *const menu_icon_blobs[4] = {
    _binary_icon_home_rgb565a8_start,
    _binary_icon_gallery_rgb565a8_start,
    _binary_icon_audio_rgb565a8_start,
    _binary_icon_settings_rgb565a8_start,
};
static lv_image_dsc_t menu_icon_dsc[4];

static const lv_style_prop_t menu_press_props[] = {LV_STYLE_BG_OPA, LV_STYLE_PROP_INV};
static lv_style_transition_dsc_t menu_press_transition = {menu_press_props, NULL, lv_anim_path_ease_out, 100, 0};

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
            lv_obj_set_style_bg_color(btn, lv_color_hex(UI_MENU_TILE_FOCUS), 0);
            lv_obj_set_style_border_width(btn, 2, 0);
            lv_obj_set_style_border_color(btn, lv_color_hex(UI_ACCENT), 0);
            lv_obj_set_style_border_opa(btn, LV_OPA_COVER, 0);
        } else {
            lv_obj_set_style_bg_color(btn, lv_color_hex(UI_MENU_TILE), 0);
            lv_obj_set_style_border_width(btn, 0, 0);
        }
    }
}

void ui_create_menu(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen, lv_color_hex(UI_MENU_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_dir(screen, LV_GRAD_DIR_NONE, 0);

    lv_obj_t *brand = ui_label(screen, "BOX3", 30, UI_TEXT);
    lv_obj_align(brand, LV_ALIGN_TOP_MID, 0, 8);
    lv_obj_t *sub = ui_label(screen, "Choose a page", 14, UI_TEXT_MUTED);
    lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 42);

    const bool portrait = ui_screen_h > ui_screen_w;
    const int gap = 14;
    const int tile_w = portrait ? 92 : 128;
    const int tile_h = portrait ? 100 : 72;
    const int grid_w = tile_w * 2 + gap;
    const int origin_x = (ui_screen_w - grid_w) / 2;
    const int origin_y = portrait ? 78 : 64;

    for (int i = 0; i < 4; ++i) {
        const int col = i % 2;
        const int row = i / 2;
        lv_obj_t *button = lv_button_create(screen);
        ui_menu_buttons[i] = button;
        lv_obj_set_size(button, tile_w, tile_h);
        lv_obj_set_pos(button, origin_x + col * (tile_w + gap), origin_y + row * (tile_h + gap));
        lv_obj_set_style_radius(button, UI_CARD_RADIUS, 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(UI_MENU_TILE), 0);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(button, 0, 0);
        lv_obj_set_style_shadow_width(button, 0, 0);
        lv_obj_set_style_outline_width(button, 0, 0);
        lv_obj_set_style_pad_all(button, 0, 0);
        lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_opa(button, LV_OPA_70, LV_STATE_PRESSED);
        lv_obj_set_style_transition(button, &menu_press_transition, LV_STATE_PRESSED);
        lv_obj_set_style_transition(button, &menu_press_transition, LV_STATE_DEFAULT);
        lv_obj_add_event_cb(button, menu_event, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        ui_bind_rgb565a8(&menu_icon_dsc[i], menu_icon_blobs[i], UI_ICON_EDGE, UI_ICON_EDGE);
        lv_obj_t *icon = lv_image_create(button);
        ui_menu_icons[i] = icon;
        lv_image_set_src(icon, &menu_icon_dsc[i]);
        if (!portrait) lv_image_set_scale(icon, 200);
        lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, portrait ? 8 : 2);

        lv_obj_t *caption = ui_label(button, menu_labels[i], 14, UI_TEXT_DIM);
        lv_obj_align(caption, LV_ALIGN_BOTTOM_MID, 0, portrait ? -8 : -6);

        ui_entrance(button, 0, 30 + i * 40);
    }
    ui_entrance(brand, 0, 0);
    ui_entrance(sub, 0, 15);
    ui_menu_focus_apply();
}
