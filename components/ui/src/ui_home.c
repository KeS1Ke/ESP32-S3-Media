#include "ui_priv.h"
#include "voice_control.h"
#include "ai_control.h"
#include "remote_control.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "box3_menu";
static lv_obj_t *ai_label;
static lv_obj_t *voice_switch;
static lv_obj_t *voice_label;
static lv_obj_t *remote_switch;
static lv_obj_t *remote_label;
static lv_obj_t *remote_qr;
static bool remote_scan_mode;
static char remote_qr_address[72];

/* Fragment stays in the browser; only the explicit pairing POST sends the PIN. */
static bool remote_pairing_url(const remote_status_t *remote, char *out, size_t cap)
{
    if (!cap) return false;
    out[0] = 0;
    if (!remote->enabled || !remote->running || remote->paired ||
        remote->error != ESP_OK || !remote->address[0] || strlen(remote->pin) != 6)
        return false;
    for (int i = 0; i < 6; ++i)
        if (remote->pin[i] < '0' || remote->pin[i] > '9') return false;
    int length = snprintf(out, cap, "%s/#pair=%s", remote->address, remote->pin);
    if (length < 0 || (size_t)length >= cap) { out[0] = 0; return false; }
    return true;
}

static void home_refresh(lv_timer_t *timer)
{
    (void)timer;
    if (ui_page != PAGE_HOME) return;
    for (int i = 0; i < 3; ++i) {
        if (!ui_home_labels[i]) return;
    }
    ai_status_t ai;ai_control_snapshot(&ai,NULL);
    if (ai_label) ui_set_text(ai_label,ai_control_phase_text(ai.phase));
    voice_status_t voice;
    voice_control_status(&voice);
    const bool media_module = SETTINGS_MODULE_ON(ui_active_modules, SETTINGS_MODULES_MEDIA);
    if (voice_label) {
        if (!media_module) ui_set_text(voice_label, "Needs a media module");
        else ui_set_text(voice_label, voice.error == ESP_ERR_NO_MEM ? "Low memory - close other features"
                                                                   : voice_control_state_text(voice.state));
    }
    if (voice_switch) {
        if (voice.enabled && media_module) lv_obj_add_state(voice_switch, LV_STATE_CHECKED);
        else lv_obj_remove_state(voice_switch, LV_STATE_CHECKED);
    }
    remote_status_t remote;
    remote_control_status(&remote);
    if (remote_label) {
        char detail[112];
        if (remote.error == ESP_ERR_NO_MEM) snprintf(detail, sizeof(detail), "Low memory - close other features");
        else if (remote.error != ESP_OK) snprintf(detail, sizeof(detail), "Phone control error");
        else if (!remote.enabled) snprintf(detail, sizeof(detail), "%s", remote.running ? "Stopping..." : "Remote off");
        else if (!remote.running) snprintf(detail, sizeof(detail), "Starting...");
        else if (!remote.address[0]) snprintf(detail, sizeof(detail), "Connect Wi-Fi on device");
        else snprintf(detail, sizeof(detail), "%s\n%s%s", remote.address,
                      remote.paired ? "Paired" : "Code: ", remote.paired ? "" : remote.pin);
        ui_set_text(remote_label, detail);
    }
    if (remote_switch) {
        if (remote.enabled) lv_obj_add_state(remote_switch, LV_STATE_CHECKED);
        else lv_obj_remove_state(remote_switch, LV_STATE_CHECKED);
    }
    if (remote_qr) {
        char payload[sizeof(remote_qr_address)];
        const bool ready = remote_pairing_url(&remote, payload, sizeof(payload));
        if (!ready) {
            lv_obj_add_flag(lv_obj_get_parent(remote_qr), LV_OBJ_FLAG_HIDDEN);
            memset(remote_qr_address, 0, sizeof(remote_qr_address));
        } else if (strcmp(remote_qr_address, payload)) {
            if (lv_qrcode_update(remote_qr, payload, strlen(payload)) == LV_RESULT_OK) {
                snprintf(remote_qr_address, sizeof(remote_qr_address), "%s", payload);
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
    ESP_LOGI(TAG, "Accent changed to %s", ui_accent_cyan ? "cool" : "warm");
    ui_rebuild_requested = true;
}

static void ai_event(lv_event_t *event)
{
    (void)event;
    ai_status_t state;ai_control_snapshot(&state,NULL);
    if (state.busy) ai_control_cancel();
    else if (ai_control_submit(NULL)!=ESP_OK && ai_label) ui_set_text(ai_label,"Check Wi-Fi / keys on phone");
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

static void weather_event(lv_event_t *event)
{
    (void)event; ui_page=PAGE_WEATHER; ui_rebuild_requested=true;
}

void ui_create_home(void)
{
    if (ui_home_timer) {
        lv_timer_delete(ui_home_timer);
        ui_home_timer = NULL;
    }
    ai_label = NULL;
    voice_switch = NULL;
    voice_label = NULL;
    remote_switch = NULL;
    remote_label = NULL;
    remote_qr = NULL;
    remote_qr_address[0] = 0;
    ui_page_header("Setting");

    const int margin = UI_MARGIN;
    const int content_w = ui_screen_w - 2 * margin;
    const bool portrait = ui_screen_h > ui_screen_w;
    const bool sensor = board_accel_ready();

    /* Compact metrics so portrait (320) fits without clipping; landscape may
       scroll a few pixels. Content lives in a scroller below the header. */
    const int stat_h = portrait ? 30 : 24;
    const int set_h = portrait ? 36 : 30;
    const int gap = portrait ? 6 : 4;
    const int device_h = 36;

    const int body_h = ui_screen_h - UI_HEADER_H;
    lv_obj_t *body = lv_obj_create(ui_root);
    lv_obj_set_pos(body, 0, UI_HEADER_H);
    lv_obj_set_size(body, ui_screen_w, body_h);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 0, 0);
    lv_obj_set_style_pad_all(body, 0, 0);
    lv_obj_set_style_radius(body, 0, 0);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);

    int y = 4;

    /* 1. Status: Sensor / Uptime / Storage */
    const char *placeholders[3] = {"Sensor", "Uptime", "Storage"};
    for (int i = 0; i < 3; ++i) {
        const int idx = i;
        const int row_y = y + i * stat_h;

        if (i > 0) {
            lv_obj_t *div = ui_hairline(body, content_w);
            lv_obj_set_pos(div, margin, row_y);
        }

        ui_home_titles[idx] = ui_label(body, placeholders[i], 14, UI_TEXT_MUTED);
        lv_obj_align(ui_home_titles[idx], LV_ALIGN_TOP_LEFT, margin, row_y + (stat_h - 14) / 2);

        ui_home_labels[idx] = ui_label(body, "...", 14, UI_TEXT);
        lv_obj_set_size(ui_home_labels[idx], content_w * 3 / 5,
                        lv_font_montserrat_14.line_height);
        lv_label_set_long_mode(ui_home_labels[idx], LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(ui_home_labels[idx], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(ui_home_labels[idx], LV_ALIGN_TOP_RIGHT, -margin, row_y + (stat_h - 14) / 2);

        ui_entrance(ui_home_titles[idx], 60 + i * 30);
        ui_entrance(ui_home_labels[idx], 70 + i * 30);
    }
    y += 3 * stat_h + gap;

    /* 2. Settings controls (from former Settings page; no Wi-Fi › yet) */
    {
        lv_obj_t *div = ui_hairline(body, content_w);
        lv_obj_set_pos(div, margin, y);
    }

    lv_obj_t *t0 = ui_label(body, "Auto rotate", 14, UI_TEXT);
    lv_obj_align(t0, LV_ALIGN_TOP_LEFT, margin, y + (portrait ? 4 : 2));
    lv_obj_t *n0 = ui_label(body, sensor ? "Tilt to flip" : "Sensor offline", 14,
                            sensor ? UI_TEXT_MUTED : UI_TEXT_DIM);
    if (portrait) {
        lv_obj_align(n0, LV_ALIGN_TOP_LEFT, margin, y + 18);
    } else {
        /* Landscape: keep one line — note sits right of the title. */
        lv_obj_align(n0, LV_ALIGN_TOP_LEFT, margin + 96, y + (set_h - 14) / 2);
    }

    ui_settings_auto_switch = lv_switch_create(body);
    lv_obj_set_size(ui_settings_auto_switch, 48, 26);
    lv_obj_align(ui_settings_auto_switch, LV_ALIGN_TOP_RIGHT, -margin, y + (set_h - 26) / 2);
    ui_switch_style(ui_settings_auto_switch);
    if (ui_auto_rotate) lv_obj_add_state(ui_settings_auto_switch, LV_STATE_CHECKED);
    if (!sensor) lv_obj_add_state(ui_settings_auto_switch, LV_STATE_DISABLED);
    lv_obj_add_event_cb(ui_settings_auto_switch, switch_event, LV_EVENT_VALUE_CHANGED, NULL);
    y += set_h;

    {
        lv_obj_t *div = ui_hairline(body, content_w);
        lv_obj_set_pos(div, margin, y);
    }

    lv_obj_t *t1 = ui_label(body, "Accent", 14, UI_TEXT);
    lv_obj_align(t1, LV_ALIGN_TOP_LEFT, margin, y + (portrait ? 4 : 2));
    lv_obj_t *n1 = ui_label(body, "Paper tint", 14, UI_TEXT_MUTED);
    if (portrait) {
        lv_obj_align(n1, LV_ALIGN_TOP_LEFT, margin, y + 18);
    } else {
        lv_obj_align(n1, LV_ALIGN_TOP_LEFT, margin + 64, y + (set_h - 14) / 2);
    }

    lv_obj_t *accent_button = ui_button_primary(body, ui_accent_cyan ? "Cool" : "Warm", 64, 28);
    lv_obj_align(accent_button, LV_ALIGN_TOP_RIGHT, -margin, y + (set_h - 28) / 2);
    lv_obj_add_event_cb(accent_button, accent_event, LV_EVENT_CLICKED, NULL);
    y += set_h + gap;

    lv_obj_t *wifi = ui_button(body, "Wi-Fi >", content_w, 40);
    lv_obj_set_pos(wifi, margin, y);
    lv_obj_add_event_cb(wifi, wifi_event, LV_EVENT_CLICKED, NULL);
    y += 44;

    lv_obj_t *weather = ui_button(body, "Weather >", content_w, 40);
    lv_obj_set_pos(weather, margin, y);
    lv_obj_add_event_cb(weather, weather_event, LV_EVENT_CLICKED, NULL);
    y += 44;

    lv_obj_t *voice_title = ui_label(body, "Voice control", 14, UI_TEXT);
    lv_obj_set_pos(voice_title, margin, y);
    voice_label = ui_label(body, "Mic off", 14, UI_TEXT_MUTED);
    lv_obj_set_pos(voice_label, margin, y + 18);
    voice_switch = lv_switch_create(body);
    lv_obj_set_size(voice_switch, 48, 26);
    lv_obj_align(voice_switch, LV_ALIGN_TOP_RIGHT, -margin, y + 6);
    ui_switch_style(voice_switch);
    /* Without any media module there is no I2S input for the microphone. */
    if (!SETTINGS_MODULE_ON(ui_active_modules, SETTINGS_MODULES_MEDIA))
        lv_obj_add_state(voice_switch, LV_STATE_DISABLED);
    lv_obj_add_event_cb(voice_switch, voice_event, LV_EVENT_VALUE_CHANGED, NULL);
    y += 44;

    lv_obj_t *ai_button = ui_button(body, "AI music: talk / cancel", content_w, 36);
    lv_obj_set_pos(ai_button, margin, y);
    lv_obj_add_event_cb(ai_button, ai_event, LV_EVENT_CLICKED, NULL);
    y += 40;
    ai_label = ui_label(body, "Configure AI + ASR on phone", 14, UI_TEXT_MUTED);
    lv_obj_set_pos(ai_label, margin, y);
    lv_obj_set_width(ai_label, content_w);
    y += 32;

    lv_obj_t *remote_title = ui_label(body, "Phone control", 14, UI_TEXT);
    lv_obj_set_pos(remote_title, margin, y + 4);
    remote_switch = lv_switch_create(body);
    lv_obj_set_size(remote_switch, 48, 26);
    lv_obj_align(remote_switch, LV_ALIGN_TOP_RIGHT, -margin, y);
    ui_switch_style(remote_switch);
    lv_obj_add_event_cb(remote_switch, remote_event, LV_EVENT_VALUE_CHANGED, NULL);
    remote_label = ui_label(body, "Remote off", 14, UI_TEXT_MUTED);
    lv_obj_set_width(remote_label, content_w);
    lv_label_set_long_mode(remote_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(remote_label, margin, y + 30);
    y += 94;

    lv_obj_t *scan = ui_button(body, remote_scan_mode ? "Address mode" : "Scan QR", content_w, 32);
    lv_obj_set_pos(scan, margin, y);
    lv_obj_add_event_cb(scan, remote_scan_event, LV_EVENT_CLICKED, NULL);
    y += 38;
    if (remote_scan_mode) {
        lv_obj_t *hint = ui_label(body, "Same Wi-Fi: scan to pair", 14, UI_TEXT_MUTED);
        lv_obj_set_width(hint, content_w);
        lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
        lv_obj_set_pos(hint, margin, y);
        y += 36;
        lv_obj_t *qr_panel = lv_obj_create(body);
        lv_obj_remove_style_all(qr_panel);
        lv_obj_set_size(qr_panel, 176, 176);
        lv_obj_set_pos(qr_panel, (ui_screen_w - 176) / 2, y);
        lv_obj_set_style_bg_color(qr_panel, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(qr_panel, LV_OPA_COVER, 0);
        lv_obj_clear_flag(qr_panel, LV_OBJ_FLAG_SCROLLABLE);
        remote_qr = lv_qrcode_create(qr_panel);
        lv_qrcode_set_size(remote_qr, 128);
        lv_qrcode_set_dark_color(remote_qr, lv_color_black());
        lv_qrcode_set_light_color(remote_qr, lv_color_white());
        /* Four modules of quiet zone even for the shortest device URL. */
        lv_obj_set_pos(remote_qr, 24, 24);
        lv_obj_add_flag(qr_panel, LV_OBJ_FLAG_HIDDEN);
        y += 184;
    }

    /* 3. Device info at the bottom of the content */
    {
        lv_obj_t *rule = ui_hairline(body, content_w);
        lv_obj_set_pos(rule, margin, y + 4);
    }
    lv_obj_t *device = ui_label(body, "BOX3 / ST7789 / CHSC5432", 14, UI_TEXT_MUTED);
    lv_obj_align(device, LV_ALIGN_TOP_MID, 0, y + 12);
    y += device_h;

    /* Give the scroller an explicit content height so short screens can scroll. */
    lv_obj_t *pad = lv_obj_create(body);
    lv_obj_set_size(pad, 1, 1);
    lv_obj_set_pos(pad, 0, y);
    lv_obj_set_style_bg_opa(pad, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(pad, 0, 0);
    lv_obj_clear_flag(pad, LV_OBJ_FLAG_CLICKABLE);

    ui_entrance(t0, 100);
    ui_entrance(ui_settings_auto_switch, 110);
    ui_entrance(t1, 130);
    ui_entrance(accent_button, 140);
    ui_entrance(device, 160);

    home_refresh(NULL);
    if (remote_qr && !lv_obj_has_flag(lv_obj_get_parent(remote_qr), LV_OBJ_FLAG_HIDDEN))
        lv_obj_scroll_to_view(lv_obj_get_parent(remote_qr), LV_ANIM_OFF);
    ui_home_timer = lv_timer_create(home_refresh, 1000, NULL);
    if (!ui_home_timer) ESP_LOGW(TAG, "home refresh timer not created");
}
