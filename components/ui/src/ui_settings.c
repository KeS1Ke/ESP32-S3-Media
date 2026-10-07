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

/* Flat track + solid knob; no glow border. */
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
    lv_obj_set_style_bg_color(sw, lv_color_hex(UI_TEXT), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(sw, 0, LV_PART_KNOB);
    lv_obj_set_style_pad_all(sw, -4, LV_PART_KNOB);
}

void ui_create_settings(void)
{
    ui_page_header("Settings");

    const bool portrait = ui_screen_h > ui_screen_w;
    const int margin = 16;
    const int gap = 12;
    const int top = 56;
    const bool sensor = board_accel_ready();

    /* Full-width stacked rows in both orientations — never side-by-side crush. */
    const int row_w = ui_screen_w - 2 * margin;
    const int avail = ui_screen_h - top - margin - 28;
    const int row_h = (avail - gap) / 2;

    lv_obj_t *auto_card = ui_card(ui_root, row_w, row_h);
    lv_obj_set_pos(auto_card, margin, top);
    lv_obj_t *auto_title = ui_label(auto_card, "Auto rotate", 14, UI_TEXT);
    lv_obj_align(auto_title, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_t *auto_note = ui_label(auto_card, sensor ? "Tilt to flip screen" : "Sensor offline", 14,
                                   sensor ? UI_TEXT_MUTED : UI_TEXT_DIM);
    lv_obj_align(auto_note, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    ui_settings_auto_switch = lv_switch_create(auto_card);
    lv_obj_set_size(ui_settings_auto_switch, 52, 28);
    lv_obj_align(ui_settings_auto_switch, LV_ALIGN_RIGHT_MID, 0, 0);
    style_switch(ui_settings_auto_switch);
    if (ui_auto_rotate) lv_obj_add_state(ui_settings_auto_switch, LV_STATE_CHECKED);
    if (!sensor) lv_obj_add_state(ui_settings_auto_switch, LV_STATE_DISABLED);
    lv_obj_add_event_cb(ui_settings_auto_switch, switch_event, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *accent_card = ui_card(ui_root, row_w, row_h);
    lv_obj_set_pos(accent_card, margin, top + row_h + gap);
    lv_obj_t *accent_title = ui_label(accent_card, "Accent", 14, UI_TEXT);
    lv_obj_align(accent_title, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_t *accent_note = ui_label(accent_card, "Theme colour", 14, UI_TEXT_MUTED);
    lv_obj_align(accent_note, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_t *accent_button = ui_button_primary(accent_card, ui_accent_cyan ? "Cyan" : "Pink", 72, 36);
    lv_obj_align(accent_button, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(accent_button, accent_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *device = ui_label(ui_root, "BOX3  ·  ST7789  ·  CHSC5432", 14, UI_TEXT_MUTED);
    lv_obj_align(device, LV_ALIGN_BOTTOM_MID, 0, -10);

    (void)portrait;
    ui_entrance(auto_card, 0, 40);
    ui_entrance(accent_card, 0, 80);
    ui_entrance(device, 0, 120);
}
