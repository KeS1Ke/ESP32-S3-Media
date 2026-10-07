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

/* The switch restyled to match the buttons: deep track, accent gradient when
   checked, bright knob with a soft accent glow. */
static void style_switch(lv_obj_t *sw)
{
    lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, lv_color_hex(UI_PANEL_DEEP), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(sw, lv_color_hex(UI_ACCENT), LV_PART_MAIN);
    lv_obj_set_style_border_opa(sw, LV_OPA_30, LV_PART_MAIN);
    lv_obj_set_style_border_width(sw, 1, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, lv_color_hex(UI_ACCENT_DEEP), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_grad_color(sw, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_grad_dir(sw, LV_GRAD_DIR_HOR, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_bg_color(sw, lv_color_hex(UI_TEXT), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(sw, 8, LV_PART_KNOB);
    lv_obj_set_style_shadow_color(sw, lv_color_hex(UI_ACCENT_DEEP), LV_PART_KNOB);
    lv_obj_set_style_shadow_opa(sw, LV_OPA_40, LV_PART_KNOB);
    lv_obj_set_style_pad_all(sw, -4, LV_PART_KNOB);
}

static void settings_card_pip(lv_obj_t *card, int card_h)
{
    lv_obj_t *pip = lv_obj_create(card);
    lv_obj_remove_style_all(pip);
    lv_obj_set_size(pip, 3, card_h - 28);
    lv_obj_align(pip, LV_ALIGN_LEFT_MID, 2, 0);
    lv_obj_set_style_radius(pip, 2, 0);
    lv_obj_set_style_bg_color(pip, lv_color_hex(UI_ACCENT_DEEP), 0);
    lv_obj_set_style_bg_grad_color(pip, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_bg_grad_dir(pip, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(pip, LV_OPA_COVER, 0);
    lv_obj_clear_flag(pip, LV_OBJ_FLAG_CLICKABLE);
}

void ui_create_settings(void)
{
    ui_page_header("Settings");
    const bool portrait = ui_screen_h > ui_screen_w;
    const int col_w = portrait ? ui_screen_w - 28 : (ui_screen_w - 38) / 2;
    const int card_h = portrait ? 88 : 112;
    const bool sensor = board_accel_ready();
    lv_obj_t *auto_card = ui_card(ui_root, col_w, card_h);
    lv_obj_set_pos(auto_card, 14, 62);
    settings_card_pip(auto_card, card_h);
    lv_obj_t *auto_title = ui_label(auto_card, "Auto rotate", 14, UI_TEXT_MUTED);
    lv_obj_set_style_text_letter_space(auto_title, 1, 0);
    lv_obj_align(auto_title, LV_ALIGN_TOP_LEFT, 12, 3);
    lv_obj_t *auto_note = ui_label(auto_card, sensor ? "Tilt the board to flip" : "Sensor offline", 14,
                                   sensor ? UI_TEXT_DIM : UI_TEXT);
    lv_obj_align(auto_note, LV_ALIGN_BOTTOM_LEFT, 12, -3);
    ui_settings_auto_switch = lv_switch_create(auto_card);
    lv_obj_set_size(ui_settings_auto_switch, 58, 32);
    lv_obj_align(ui_settings_auto_switch, LV_ALIGN_RIGHT_MID, -2, 0);
    style_switch(ui_settings_auto_switch);
    if (ui_auto_rotate) lv_obj_add_state(ui_settings_auto_switch, LV_STATE_CHECKED);
    if (!sensor) lv_obj_add_state(ui_settings_auto_switch, LV_STATE_DISABLED);
    lv_obj_add_event_cb(ui_settings_auto_switch, switch_event, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *accent_card = ui_card(ui_root, col_w, card_h);
    lv_obj_set_pos(accent_card, portrait ? 14 : 24 + col_w, portrait ? 158 : 62);
    settings_card_pip(accent_card, card_h);
    lv_obj_t *accent_title = ui_label(accent_card, "Accent", 14, UI_TEXT_MUTED);
    lv_obj_set_style_text_letter_space(accent_title, 1, 0);
    lv_obj_align(accent_title, LV_ALIGN_TOP_LEFT, 12, 3);
    lv_obj_t *accent_note = ui_label(accent_card, "Borders, fills and glow", 14, UI_TEXT_DIM);
    lv_obj_align(accent_note, LV_ALIGN_BOTTOM_LEFT, 12, -3);
    lv_obj_t *accent_button = ui_button_primary(accent_card, ui_accent_cyan ? "Cyan" : "Pink", 84, 40);
    lv_obj_align(accent_button, LV_ALIGN_RIGHT_MID, -2, 0);
    lv_obj_add_event_cb(accent_button, accent_event, LV_EVENT_CLICKED, NULL);

    /* Device chip: a quiet glass pill instead of a bare footer label. */
    lv_obj_t *chip = lv_obj_create(ui_root);
    lv_obj_remove_style_all(chip);
    lv_obj_set_size(chip, LV_SIZE_CONTENT, 28);
    lv_obj_set_style_pad_hor(chip, 12, 0);
    lv_obj_set_style_pad_ver(chip, 4, 0);
    lv_obj_set_style_radius(chip, 14, 0);
    lv_obj_set_style_bg_color(chip, lv_color_hex(UI_PANEL), 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_70, 0);
    lv_obj_set_style_border_color(chip, lv_color_hex(UI_HAIRLINE), 0);
    lv_obj_set_style_border_opa(chip, LV_OPA_10, 0);
    lv_obj_set_style_border_width(chip, 1, 0);
    lv_obj_clear_flag(chip, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *device = ui_label(chip, "BOX3 | ST7789 | CHSC5432", 14, UI_TEXT_MUTED);
    lv_obj_center(device);
    lv_obj_align(chip, LV_ALIGN_BOTTOM_MID, 0, -8);
    ui_entrance(auto_card, 10, 60);
    ui_entrance(accent_card, 10, 120);
    ui_entrance(chip, 0, 200);
}
