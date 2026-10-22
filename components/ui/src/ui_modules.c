#include "ui_priv.h"

#include "esp_log.h"
#include "esp_system.h"

static const char *TAG = "box3_menu";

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
    {SETTINGS_MODULE_PLANS, "Plans", "OpenCode Go usage"},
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
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Settings save failed: %s", esp_err_to_name(err));
        lv_obj_t *hint = lv_event_get_user_data(event);
        ui_set_text(hint, "Save failed. Please retry.");
        lv_obj_scroll_to_view(hint, LV_ANIM_OFF);
        return;
    }
    ESP_LOGI(TAG, "Restart requested from Modules");
    esp_restart();
}

void ui_create_modules(void)
{
    ui_page_header("Modules");

    const int margin = UI_MARGIN;
    const int content_w = ui_screen_w - 2 * margin;
    const bool portrait = ui_screen_h > ui_screen_w;
    const int row_h = portrait ? 46 : 40;

    /* Compact scroller like Setting: six rows plus the hint and the restart
       action do not fit a 320x240 body without scrolling. */
    lv_obj_t *body = lv_obj_create(ui_root);
    lv_obj_set_pos(body, 0, UI_HEADER_H);
    lv_obj_set_size(body, ui_screen_w, ui_screen_h - UI_HEADER_H);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 0, 0);
    lv_obj_set_style_pad_all(body, 0, 0);
    lv_obj_set_style_radius(body, 0, 0);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *hint = ui_label(body, "Changes apply after restart.", 14, UI_TEXT_MUTED);
    lv_obj_set_width(hint, content_w);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(hint, margin, 4);
    int y = portrait ? 44 : 26;

    for (int i = 0; i < MODULE_ROW_COUNT; ++i) {
        if (i > 0) {
            lv_obj_t *div = ui_hairline(body, content_w);
            lv_obj_set_pos(div, margin, y);
        }
        lv_obj_t *title = ui_label(body, module_rows[i].title, 14, UI_TEXT);
        lv_obj_set_pos(title, margin, y + 4);
        lv_obj_t *note = ui_label(body, module_rows[i].note, 14, UI_TEXT_MUTED);
        lv_obj_set_pos(note, margin, y + (portrait ? 22 : 20));

        lv_obj_t *sw = lv_switch_create(body);
        lv_obj_set_size(sw, 48, 26);
        lv_obj_align(sw, LV_ALIGN_TOP_RIGHT, -margin, y + (row_h - 26) / 2);
        ui_switch_style(sw);
        if (SETTINGS_MODULE_ON(ui_modules, module_rows[i].mask)) lv_obj_add_state(sw, LV_STATE_CHECKED);
        lv_obj_add_event_cb(sw, module_event, LV_EVENT_VALUE_CHANGED, (void *)(uintptr_t)module_rows[i].mask);

        ui_entrance(title, 60 + i * 20);
        ui_entrance(note, 70 + i * 20);
        ui_entrance(sw, 80 + i * 20);
        y += row_h;
    }

    {
        lv_obj_t *div = ui_hairline(body, content_w);
        lv_obj_set_pos(div, margin, y);
    }
    lv_obj_t *restart = ui_button_primary(body, "Restart now", content_w, 34);
    lv_obj_set_pos(restart, margin, y + 8);
    lv_obj_add_event_cb(restart, restart_event, LV_EVENT_CLICKED, hint);
    y += 50;

    /* Explicit content height for the scroller (same trick as Setting). */
    lv_obj_t *pad = lv_obj_create(body);
    lv_obj_set_size(pad, 1, 1);
    lv_obj_set_pos(pad, 0, y);
    lv_obj_set_style_bg_opa(pad, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(pad, 0, 0);
    lv_obj_clear_flag(pad, LV_OBJ_FLAG_CLICKABLE);

    ui_entrance(hint, 40);
    ui_entrance(restart, 60 + MODULE_ROW_COUNT * 20);
}
