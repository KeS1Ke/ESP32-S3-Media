#include "ui_priv.h"

#include "esp_log.h"

static const char *TAG = "box3_menu";

static void switch_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED) return;
    ui_auto_rotate = lv_obj_has_state(lv_event_get_target(event), LV_STATE_CHECKED);
    ESP_LOGI(TAG, "Auto rotate %s", ui_auto_rotate ? "enabled" : "disabled");
}

static void accent_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    ui_accent_cyan = !ui_accent_cyan;
    ESP_LOGI(TAG, "Accent changed to %s", ui_accent_cyan ? "cyan" : "pink");
    ui_rebuild_requested = true;
}

void ui_create_settings(void)
{
    ui_page_header("Settings");
    const bool portrait = ui_screen_h > ui_screen_w;
    const int col_w = portrait ? ui_screen_w - 24 : (ui_screen_w - 36) / 2;
    const bool sensor = board_accel_ready();
    lv_obj_t *auto_card = lv_obj_create(ui_root);
    lv_obj_set_size(auto_card, col_w, portrait ? 82 : 108);
    lv_obj_set_pos(auto_card, 12, 60);
    lv_obj_set_style_bg_color(auto_card, lv_color_hex(UI_PANEL), 0);
    lv_obj_set_style_bg_opa(auto_card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(auto_card, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_border_width(auto_card, 1, 0);
    lv_obj_set_style_radius(auto_card, 12, 0);
    lv_obj_clear_flag(auto_card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *auto_title = ui_label(auto_card, "Auto rotate", 14, UI_TEXT);
    lv_obj_align(auto_title, LV_ALIGN_TOP_LEFT, 6, 5);
    ui_settings_auto_switch = lv_switch_create(auto_card);
    lv_obj_set_size(ui_settings_auto_switch, 64, 40);
    lv_obj_align(ui_settings_auto_switch, LV_ALIGN_RIGHT_MID, -4, 0);
    if (ui_auto_rotate) lv_obj_add_state(ui_settings_auto_switch, LV_STATE_CHECKED);
    if (!sensor) lv_obj_add_state(ui_settings_auto_switch, LV_STATE_DISABLED);
    lv_obj_add_event_cb(ui_settings_auto_switch, switch_event, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_t *auto_note = ui_label(auto_card, sensor ? "" : "Sensor offline", 14, UI_TEXT);
    lv_obj_align(auto_note, LV_ALIGN_BOTTOM_LEFT, 6, -2);

    lv_obj_t *accent_card = lv_obj_create(ui_root);
    lv_obj_set_size(accent_card, col_w, portrait ? 82 : 108);
    lv_obj_set_pos(accent_card, portrait ? 12 : 24 + col_w, portrait ? 152 : 60);
    lv_obj_set_style_bg_color(accent_card, lv_color_hex(UI_PANEL), 0);
    lv_obj_set_style_bg_opa(accent_card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(accent_card, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_border_width(accent_card, 1, 0);
    lv_obj_set_style_radius(accent_card, 12, 0);
    lv_obj_clear_flag(accent_card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *accent_title = ui_label(accent_card, "Accent", 14, UI_TEXT);
    lv_obj_align(accent_title, LV_ALIGN_TOP_LEFT, 6, 5);
    lv_obj_t *accent_button = ui_button(accent_card, ui_accent_cyan ? "Cyan" : "Pink", 80, 42);
    lv_obj_align(accent_button, LV_ALIGN_BOTTOM_RIGHT, -4, -4);
    lv_obj_add_event_cb(accent_button, accent_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *device = ui_label(ui_root, "BOX3 | ST7789 | CHSC5432", 14, UI_TEXT);
    lv_obj_align(device, portrait ? LV_ALIGN_BOTTOM_MID : LV_ALIGN_BOTTOM_LEFT, portrait ? 0 : 12, -12);
}
