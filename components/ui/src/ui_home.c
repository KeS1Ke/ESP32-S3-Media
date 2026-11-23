#include "ui_priv.h"
#include "voice_control.h"
#include "remote_control.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "box3_menu";
static lv_obj_t *voice_switch;
static lv_obj_t *voice_label;
static lv_obj_t *remote_switch;
static lv_obj_t *remote_label;
static lv_obj_t *remote_qr;
static bool remote_scan_mode;
static char remote_qr_address[48];

static void home_refresh(lv_timer_t *timer)
{
    (void)timer;
    if (ui_page != PAGE_HOME) return;
    voice_status_t voice;
    voice_control_status(&voice);
    const bool media_module = SETTINGS_MODULE_ON(ui_active_modules, SETTINGS_MODULES_MEDIA);
    const bool audio_module = SETTINGS_MODULE_ON(ui_active_modules, SETTINGS_MODULE_AUDIO);
    if (!audio_module) ui_set_text(voice_label, "Needs Audio module");
    else ui_set_text(voice_label, voice.error == ESP_ERR_NO_MEM ? "Low memory - close other features"
                                                               : voice_control_state_text(voice.state));
    if (voice.enabled && audio_module) lv_obj_add_state(voice_switch, LV_STATE_CHECKED);
    else lv_obj_remove_state(voice_switch, LV_STATE_CHECKED);

    remote_status_t remote;
    remote_control_status(&remote);
    char detail[112];
    if (remote.error == ESP_ERR_NO_MEM) snprintf(detail, sizeof(detail), "Low memory - close other features");
    else if (remote.error != ESP_OK) snprintf(detail, sizeof(detail), "Phone control error");
    else if (!remote.enabled) snprintf(detail, sizeof(detail), "%s", remote.running ? "Stopping..." : "Remote off");
    else if (!remote.running) snprintf(detail, sizeof(detail), "Starting...");
    else if (!remote.address[0]) snprintf(detail, sizeof(detail), "Connect Wi-Fi on device");
    else snprintf(detail, sizeof(detail), "%s\n%s%s", remote.address,
                  remote.paired ? "Paired" : "Code: ", remote.paired ? "" : remote.pin);
    ui_set_text(remote_label, detail);
    if (remote.enabled) lv_obj_add_state(remote_switch, LV_STATE_CHECKED);
    else lv_obj_remove_state(remote_switch, LV_STATE_CHECKED);
    if (remote_qr) {
        const bool ready = remote.enabled && remote.running &&
                           remote.error == ESP_OK && remote.address[0];
        if (!ready) {
            lv_obj_add_flag(lv_obj_get_parent(remote_qr), LV_OBJ_FLAG_HIDDEN);
            remote_qr_address[0] = 0;
        } else if (strcmp(remote_qr_address, remote.address)) {
            if (lv_qrcode_update(remote_qr, remote.address, strlen(remote.address)) == LV_RESULT_OK) {
                snprintf(remote_qr_address, sizeof(remote_qr_address), "%s", remote.address);
                lv_obj_remove_flag(lv_obj_get_parent(remote_qr), LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(lv_obj_get_parent(remote_qr), LV_OBJ_FLAG_HIDDEN);
                ui_set_text(remote_label, "QR unavailable - use address mode");
            }
        }
    }
    char text[3][48];
    const uint64_t uptime = (uint64_t)esp_timer_get_time() / 1000000ULL;
    char summary[24];
    if (media_module) media_sd_summary(summary, sizeof(summary));
    else snprintf(summary, sizeof(summary), "off");
    snprintf(text[0], sizeof(text[0]), "%s", board_accel_ready() ? "Online" : "Offline");
    snprintf(text[1], sizeof(text[1]), "%llu m %llu s",
             (unsigned long long)(uptime / 60), (unsigned long long)(uptime % 60));
    snprintf(text[2], sizeof(text[2]), "SD %s / %u KB", summary,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024));
    for (int i = 0; i < 3; ++i) {
        ui_set_text(ui_home_labels[i], text[i]);
    }
}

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
    ESP_LOGI(TAG, "Accent changed to %s", ui_accent_cyan ? "green" : "blue");
    ui_rebuild_requested = true;
}

static void voice_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED) return;
    bool enabled = lv_obj_has_state(lv_event_get_target(event), LV_STATE_CHECKED);
    if (voice_control_enable(enabled) != ESP_OK) {
        lv_obj_remove_state(lv_event_get_target(event), LV_STATE_CHECKED);
    }
    home_refresh(NULL);
}

static void remote_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED) return;
    bool enabled = lv_obj_has_state(lv_event_get_target(event), LV_STATE_CHECKED);
    if (remote_control_enable(enabled) != ESP_OK)
        lv_obj_remove_state(lv_event_get_target(event), LV_STATE_CHECKED);
    home_refresh(NULL);
}

static void wifi_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    ui_page = PAGE_WIFI;
    ui_rebuild_requested = true;
}

static void remote_scan_event(lv_event_t *event)
{
    (void)event;
    remote_scan_mode = !remote_scan_mode;
    ui_rebuild_requested = true;
}

static lv_obj_t *home_card(lv_obj_t *parent, int width, bool tonal, int pad_row)
{
    lv_obj_t *card = ui_card(parent, width, LV_SIZE_CONTENT);
    if (tonal) lv_obj_set_style_bg_color(card, lv_color_hex(UI_SURFACE_TONAL), 0);
    lv_obj_set_style_pad_hor(card, 10, 0);
    lv_obj_set_style_pad_ver(card, 8, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(card, pad_row, 0);
    return card;
}

static lv_obj_t *home_row(lv_obj_t *parent, int width, int height)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, width, height);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return row;
}

void ui_create_home(void)
{
    voice_switch = NULL;
    voice_label = NULL;
    remote_switch = NULL;
    remote_label = NULL;
    remote_qr = NULL;
    remote_qr_address[0] = 0;
    ui_page_header("Setting");

    const int margin = UI_MARGIN;
    const int content_w = ui_screen_w - 2 * margin;
    const int inner_w = content_w - 22;
    const bool portrait = ui_screen_h > ui_screen_w;
    const bool sensor = board_accel_ready();
    const int stat_h = portrait ? 24 : 22;

    lv_obj_t *body = ui_scroll_body(ui_root, 12);
    if (portrait) lv_obj_set_style_pad_row(body, 8, 0);

    /* 1. System status card (tonal surface for subtle visual hierarchy) */
    lv_obj_t *stat_card = home_card(body, content_w, true, portrait ? 4 : 3);
    const char *placeholders[3] = {"Sensor", "Uptime", "Storage"};
    for (int i = 0; i < 3; ++i) {
        if (i > 0) ui_hairline(stat_card, inner_w);
        lv_obj_t *row = home_row(stat_card, inner_w, stat_h);

        lv_obj_t *title = ui_label(row, placeholders[i], 14, UI_TEXT_MUTED);
        lv_obj_align(title, LV_ALIGN_LEFT_MID, 0, 0);

        ui_home_labels[i] = ui_label(row, "...", 14, UI_TEXT);
        ui_single_line_dot(ui_home_labels[i], inner_w - 66);
        lv_obj_set_style_text_align(ui_home_labels[i], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(ui_home_labels[i], LV_ALIGN_RIGHT_MID, 0, 0);

        ui_entrance(title, 60 + i * 30);
        ui_entrance(ui_home_labels[i], 70 + i * 30);
    }

    /* 2. Display & Theme card */
    lv_obj_t *disp_card = home_card(body, content_w, false, 6);
    lv_obj_t *row0 = home_row(disp_card, inner_w, 34);
    lv_obj_t *t0 = ui_label(row0, "Auto rotate", 14, UI_TEXT);
    lv_obj_set_pos(t0, 0, 0);
    lv_obj_t *n0 = ui_label(row0, sensor ? "Tilt to flip" : "Sensor offline", 12,
                            sensor ? UI_TEXT_MUTED : UI_TEXT_DIM);
    lv_obj_set_pos(n0, 0, 18);

    lv_obj_t *auto_switch = lv_switch_create(row0);
    lv_obj_set_size(auto_switch, 48, 26);
    lv_obj_align(auto_switch, LV_ALIGN_RIGHT_MID, 0, 0);
    ui_switch_style(auto_switch);
    if (ui_auto_rotate) lv_obj_add_state(auto_switch, LV_STATE_CHECKED);
    if (!sensor) lv_obj_add_state(auto_switch, LV_STATE_DISABLED);
    lv_obj_add_event_cb(auto_switch, switch_event, LV_EVENT_VALUE_CHANGED, NULL);

    ui_hairline(disp_card, inner_w);

    lv_obj_t *row1 = home_row(disp_card, inner_w, 34);
    lv_obj_t *t1 = ui_label(row1, "Accent", 14, UI_TEXT);
    lv_obj_set_pos(t1, 0, 0);
    lv_obj_t *n1 = ui_label(row1, "Google theme", 12, UI_TEXT_MUTED);
    lv_obj_set_pos(n1, 0, 18);

    lv_obj_t *accent_button = ui_button_primary(row1, ui_accent_cyan ? "Green" : "Blue", 68, 28);
    lv_obj_align(accent_button, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(accent_button, accent_event, LV_EVENT_CLICKED, NULL);

    /* 3. Connectivity & Services card */
    lv_obj_t *conn_card = home_card(body, content_w, false, 8);
    lv_obj_t *wifi = ui_button(conn_card, "Wi-Fi >", inner_w, 36);
    lv_obj_add_event_cb(wifi, wifi_event, LV_EVENT_CLICKED, NULL);

    ui_hairline(conn_card, inner_w);

    lv_obj_t *voice_row = home_row(conn_card, inner_w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(voice_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(voice_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *voice_col = home_row(voice_row, inner_w - 56, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(voice_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(voice_col, 2, 0);
    lv_obj_t *voice_title = ui_label(voice_col, "Voice control", 14, UI_TEXT);
    voice_label = ui_label(voice_col, "Mic off", 12, UI_TEXT_MUTED);
    lv_obj_set_width(voice_label, inner_w - 56);
    lv_label_set_long_mode(voice_label, LV_LABEL_LONG_WRAP);
    voice_switch = lv_switch_create(voice_row);
    lv_obj_set_size(voice_switch, 48, 26);
    ui_switch_style(voice_switch);
    /* Voice commands control Audio playback, which is gated on SETTINGS_MODULE_AUDIO. */
    if (!SETTINGS_MODULE_ON(ui_active_modules, SETTINGS_MODULE_AUDIO))
        lv_obj_add_state(voice_switch, LV_STATE_DISABLED);
    lv_obj_add_event_cb(voice_switch, voice_event, LV_EVENT_VALUE_CHANGED, NULL);

    ui_hairline(conn_card, inner_w);

    lv_obj_t *remote_col = home_row(conn_card, inner_w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(remote_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(remote_col, 4, 0);
    lv_obj_t *remote_top = home_row(remote_col, inner_w, 28);
    lv_obj_t *remote_title = ui_label(remote_top, "Phone control", 14, UI_TEXT);
    lv_obj_align(remote_title, LV_ALIGN_LEFT_MID, 0, 0);
    remote_switch = lv_switch_create(remote_top);
    lv_obj_set_size(remote_switch, 48, 26);
    lv_obj_align(remote_switch, LV_ALIGN_RIGHT_MID, 0, 0);
    ui_switch_style(remote_switch);
    lv_obj_add_event_cb(remote_switch, remote_event, LV_EVENT_VALUE_CHANGED, NULL);
    remote_label = ui_label(remote_col, "Remote off", 12, UI_TEXT_MUTED);
    lv_obj_set_width(remote_label, inner_w);
    lv_label_set_long_mode(remote_label, LV_LABEL_LONG_WRAP);

    lv_obj_t *scan = ui_button(conn_card, remote_scan_mode ? "Address mode" : "Scan QR", inner_w, 32);
    lv_obj_add_event_cb(scan, remote_scan_event, LV_EVENT_CLICKED, NULL);
    if (remote_scan_mode) {
        lv_obj_t *hint = ui_label(conn_card, "Same Wi-Fi: scan, then enter code", 12, UI_TEXT_MUTED);
        lv_obj_set_width(hint, inner_w);
        lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
        lv_obj_t *qr_panel = lv_obj_create(conn_card);
        lv_obj_remove_style_all(qr_panel);
        lv_obj_set_size(qr_panel, 176, 176);
        lv_obj_set_style_radius(qr_panel, UI_CARD_RADIUS, 0);
        lv_obj_set_style_bg_color(qr_panel, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(qr_panel, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(qr_panel, 1, 0);
        lv_obj_set_style_border_color(qr_panel, lv_color_hex(UI_HAIRLINE), 0);
        lv_obj_set_style_border_opa(qr_panel, LV_OPA_COVER, 0);
        lv_obj_clear_flag(qr_panel, LV_OBJ_FLAG_SCROLLABLE);
        remote_qr = lv_qrcode_create(qr_panel);
        lv_qrcode_set_size(remote_qr, 128);
        lv_qrcode_set_dark_color(remote_qr, lv_color_black());
        lv_qrcode_set_light_color(remote_qr, lv_color_white());
        /* Four modules of quiet zone even for the shortest device URL. */
        lv_obj_center(remote_qr);
        lv_obj_add_flag(qr_panel, LV_OBJ_FLAG_HIDDEN);
    }

    /* 4. Footer */
    lv_obj_t *device = ui_label(body, "ESP32-S3-BOX-3 • Material 3", 12, UI_TEXT_MUTED);

    ui_entrance(t0, 100);
    ui_entrance(auto_switch, 110);
    ui_entrance(t1, 130);
    ui_entrance(accent_button, 140);
    ui_entrance(voice_title, 150);
    ui_entrance(device, 160);

    home_refresh(NULL);
    if (remote_qr && !lv_obj_has_flag(lv_obj_get_parent(remote_qr), LV_OBJ_FLAG_HIDDEN))
        lv_obj_scroll_to_view_recursive(lv_obj_get_parent(remote_qr), LV_ANIM_OFF);
    ui_home_timer = lv_timer_create(home_refresh, 1000, NULL);
    if (!ui_home_timer) ESP_LOGW(TAG, "home refresh timer not created");
}
