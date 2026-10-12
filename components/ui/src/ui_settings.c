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
    ESP_LOGI(TAG, "Accent changed to %s", ui_accent_cyan ? "cool" : "warm");
    ui_rebuild_requested = true;
}

static void wifi_row_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    ui_page = PAGE_WIFI;
    ui_rebuild_requested = true;
}

static void style_switch(lv_obj_t *sw)
{
    lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, lv_color_hex(UI_PANEL_DEEP), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(sw, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_grad_dir(sw, LV_GRAD_DIR_NONE, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_bg_color(sw, lv_color_hex(UI_PANEL), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(sw, 0, LV_PART_KNOB);
    lv_obj_set_style_pad_all(sw, -4, LV_PART_KNOB);
}

void ui_create_settings(void)
{
    ui_page_header("Settings");

    const int margin = UI_MARGIN;
    const int top = UI_HEADER_H + 8;
    const int content_w = ui_screen_w - 2 * margin;
    const bool sensor = board_accel_ready();
    const int row_h = 44;

    /* Same vocabulary as Home: hairline list rows, no stacked cards. */
    lv_obj_t *t0 = ui_label(ui_root, "Auto rotate", 14, UI_TEXT);
    lv_obj_align(t0, LV_ALIGN_TOP_LEFT, margin, top + 10);
    lv_obj_t *n0 = ui_label(ui_root, sensor ? "Tilt to flip" : "Sensor offline", 14,
                            sensor ? UI_TEXT_MUTED : UI_TEXT_DIM);
    lv_obj_align(n0, LV_ALIGN_TOP_LEFT, margin, top + 26);

    ui_settings_auto_switch = lv_switch_create(ui_root);
    lv_obj_set_size(ui_settings_auto_switch, 48, 26);
    lv_obj_align(ui_settings_auto_switch, LV_ALIGN_TOP_RIGHT, -margin, top + 12);
    style_switch(ui_settings_auto_switch);
    if (ui_auto_rotate) lv_obj_add_state(ui_settings_auto_switch, LV_STATE_CHECKED);
    if (!sensor) lv_obj_add_state(ui_settings_auto_switch, LV_STATE_DISABLED);
    lv_obj_add_event_cb(ui_settings_auto_switch, switch_event, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *div = ui_hairline(ui_root, content_w);
    lv_obj_set_pos(div, margin, top + row_h);

    lv_obj_t *t1 = ui_label(ui_root, "Accent", 14, UI_TEXT);
    lv_obj_align(t1, LV_ALIGN_TOP_LEFT, margin, top + row_h + 10);
    lv_obj_t *n1 = ui_label(ui_root, "Paper tint", 14, UI_TEXT_MUTED);
    lv_obj_align(n1, LV_ALIGN_TOP_LEFT, margin, top + row_h + 26);

    lv_obj_t *accent_button = ui_button_primary(ui_root, ui_accent_cyan ? "Cool" : "Warm", 64, 30);
    lv_obj_align(accent_button, LV_ALIGN_TOP_RIGHT, -margin, top + row_h + 10);
    lv_obj_add_event_cb(accent_button, accent_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *div2 = ui_hairline(ui_root, content_w);
    lv_obj_set_pos(div2, margin, top + 2 * row_h);

    /* Wi-Fi › row: whole row is the tap target, opens PAGE_WIFI. */
    lv_obj_t *wifi_row = lv_obj_create(ui_root);
    lv_obj_remove_style_all(wifi_row);
    lv_obj_set_size(wifi_row, content_w, row_h - 2);
    lv_obj_set_pos(wifi_row, margin, top + 2 * row_h + 1);
    lv_obj_add_flag(wifi_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(wifi_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(wifi_row, wifi_row_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *t2 = ui_label(wifi_row, "Wi-Fi", 14, UI_TEXT);
    lv_obj_align(t2, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *wifi_icon = ui_wifi_status_icon_create(wifi_row);
    lv_obj_align(wifi_icon, LV_ALIGN_RIGHT_MID, -20, 0);
    lv_obj_t *chev = ui_label(wifi_row, LV_SYMBOL_RIGHT, 14, UI_TEXT_MUTED);
    lv_obj_align(chev, LV_ALIGN_RIGHT_MID, 0, 0);

    lv_obj_t *rule = ui_hairline(ui_root, content_w);
    lv_obj_align(rule, LV_ALIGN_BOTTOM_MID, 0, -34);

    lv_obj_t *device = ui_label(ui_root, "BOX3 / ST7789 / CHSC5432", 14, UI_TEXT_MUTED);
    lv_obj_align(device, LV_ALIGN_BOTTOM_MID, 0, -14);

    ui_entrance(t0, 0, 40);
    ui_entrance(ui_settings_auto_switch, 0, 50);
    ui_entrance(t1, 0, 70);
    ui_entrance(accent_button, 0, 80);
    ui_entrance(wifi_row, 0, 100);
    ui_entrance(device, 0, 120);
}
