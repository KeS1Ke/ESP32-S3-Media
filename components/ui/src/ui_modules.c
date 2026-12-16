#include "ui_priv.h"

#include "esp_log.h"
#include "esp_system.h"

static const char *TAG = "s3media_menu";

/* One row per desktop block. The mask is both the settings bit and the switch's
   user data, so this list cannot drift from settings_module_t. */
static const struct {
    uint32_t mask;
    const char *title;
    const char *note;
} module_rows[] = {
    {SETTINGS_MODULE_SETTING, "Setting", "Wi-Fi, voice, phone"},
    {SETTINGS_MODULE_GALLERY, "Gallery", "SD pictures"},
    {SETTINGS_MODULE_VIDEO, "Video", "AVI playback"},
    {SETTINGS_MODULE_AUDIO, "Audio", "Music and speaker"},
    {SETTINGS_MODULE_CAMERA, "Camera", "Preview and capture"},
};
#define MODULE_ROW_COUNT (int)(sizeof(module_rows) / sizeof(module_rows[0]))

static void module_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED) return;
    const uint32_t mask = (uint32_t)(uintptr_t)lv_event_get_user_data(event);
    const bool on = lv_obj_has_state(lv_event_get_target(event), LV_STATE_CHECKED);
    ui_modules = on ? (ui_modules | mask) : (ui_modules & ~mask);
    ESP_LOGI(TAG, "Module 0x%02x %s; requested mask 0x%02x", (unsigned)mask, on ? "on" : "off",
             (unsigned)ui_modules);
}

/* A restart is the only way the skipped boot steps can change, so persist the
   current snapshot synchronously and then reboot. */
static void restart_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    settings_t settings = {.auto_rotate = ui_auto_rotate, .accent_cyan = ui_accent_cyan, .modules = ui_modules};
    esp_err_t err = settings_store_save_now(&settings);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Restart requested from Modules");
        esp_restart();
        return;
    }
    ESP_LOGW(TAG, "Settings save failed: %s", esp_err_to_name(err));
    lv_obj_t *hint = lv_event_get_user_data(event);
    ui_set_text(hint, "Save failed. Please retry.");
    lv_obj_set_style_bg_color(hint, lv_color_hex(0xFCE8E6), 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(UI_DANGER), 0);
    lv_obj_scroll_to_view(hint, LV_ANIM_OFF);
}

void ui_create_modules(void)
{
    ui_page_header("Modules");

    const int margin = UI_MARGIN;
    const int content_w = ui_screen_w - 2 * margin;
    const int inner_w = content_w - 22;
    const bool portrait = ui_screen_h > ui_screen_w;
    const int row_h = portrait ? 46 : 44;

    /* Compact scroller: five module cards plus banner and restart button. */
    lv_obj_t *body = ui_scroll_body(ui_root, 12);

    lv_obj_t *hint = ui_label(body, "Changes apply after restart.", 12, UI_ON_ACCENT_SOFT);
    lv_obj_set_width(hint, content_w);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_bg_color(hint, lv_color_hex(UI_ACCENT_SOFT), 0);
    lv_obj_set_style_bg_opa(hint, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(hint, 10, 0);
    lv_obj_set_style_pad_hor(hint, 10, 0);
    lv_obj_set_style_pad_ver(hint, 7, 0);

    for (int i = 0; i < MODULE_ROW_COUNT; ++i) {
        lv_obj_t *row = ui_card(body, content_w, row_h);
        lv_obj_set_style_radius(row, 10, 0);
        lv_obj_set_style_pad_hor(row, 10, 0);
        lv_obj_set_style_pad_ver(row, 5, 0);

        lv_obj_t *title = ui_label(row, module_rows[i].title, 14, UI_TEXT);
        lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);
        lv_obj_t *note = ui_label(row, module_rows[i].note, 12, UI_TEXT_MUTED);
        ui_single_line_dot(note, inner_w - 56);
        lv_obj_align(note, LV_ALIGN_BOTTOM_LEFT, 0, 0);

        lv_obj_t *sw = lv_switch_create(row);
        lv_obj_set_size(sw, 48, 26);
        lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 0);
        ui_switch_style(sw);
        if (SETTINGS_MODULE_ON(ui_modules, module_rows[i].mask)) lv_obj_add_state(sw, LV_STATE_CHECKED);
        lv_obj_add_event_cb(sw, module_event, LV_EVENT_VALUE_CHANGED, (void *)(uintptr_t)module_rows[i].mask);

        ui_entrance(title, 60 + i * 20);
        ui_entrance(note, 70 + i * 20);
        ui_entrance(sw, 80 + i * 20);
    }

    lv_obj_t *restart = ui_button_primary(body, "Restart now", content_w, 36);
    lv_obj_add_event_cb(restart, restart_event, LV_EVENT_CLICKED, hint);

    ui_entrance(hint, 40);
    ui_entrance(restart, 60 + MODULE_ROW_COUNT * 20);
}
