#include "ui_priv.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "box3_menu";

static const char *orientation_name(void)
{
    switch (ui_orientation) {
    case BOARD_ORIENT_LANDSCAPE: return "Landscape";
    case BOARD_ORIENT_PORTRAIT: return "Portrait";
    case BOARD_ORIENT_LANDSCAPE_INV: return "Landscape 180";
    case BOARD_ORIENT_PORTRAIT_INV: return "Portrait 180";
    }
    return "Unknown";
}

static void home_refresh(lv_timer_t *timer)
{
    (void)timer;
    if (ui_page != PAGE_HOME) return;
    /* The timer must not touch labels that a rebuild already deleted. */
    for (int i = 0; i < 4; ++i) {
        if (!ui_home_labels[i]) return;
    }
    char text[4][48];
    const uint64_t uptime = (uint64_t)esp_timer_get_time() / 1000000ULL;
    char summary[24];
    media_sd_summary(summary, sizeof(summary));
    snprintf(text[0], sizeof(text[0]), "Display\n%s", orientation_name());
    snprintf(text[1], sizeof(text[1]), "SC7A20H\n%s", board_accel_ready() ? "Online" : "Offline");
    snprintf(text[2], sizeof(text[2]), "Uptime\n%llu min %llu sec",
             (unsigned long long)(uptime / 60), (unsigned long long)(uptime % 60));
    snprintf(text[3], sizeof(text[3]), "SD %s\nMem %u KB", summary,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024));
    for (int i = 0; i < 4; ++i) {
        /* The timer fires every second but most values change slowly: skip the
           relayout when the text is unchanged. */
        const char *current = lv_label_get_text(ui_home_labels[i]);
        if (!current || strcmp(current, text[i]) != 0) lv_label_set_text(ui_home_labels[i], text[i]);
    }
}

void ui_create_home(void)
{
    /* The shell deletes the timer on page changes; this makes a direct rebuild
       leak-proof too. */
    if (ui_home_timer) {
        lv_timer_delete(ui_home_timer);
        ui_home_timer = NULL;
    }
    ui_page_header("Home");
    const bool portrait = ui_screen_h > ui_screen_w;
    const int margin = 12;
    const int gap = 8;
    const int card_w = portrait ? ui_screen_w - 2 * margin : (ui_screen_w - 2 * margin - gap) / 2;
    const int card_h = portrait ? 52 : 66;
    for (int i = 0; i < 4; ++i) {
        const int col = portrait ? 0 : i % 2;
        const int row = portrait ? i : i / 2;
        lv_obj_t *card = lv_obj_create(ui_root);
        lv_obj_set_size(card, card_w, card_h);
        lv_obj_set_pos(card, margin + col * (card_w + gap), 58 + row * (card_h + gap));
        lv_obj_set_style_bg_color(card, lv_color_hex(UI_PANEL), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_90, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(UI_ACCENT), 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_radius(card, 12, 0);
        lv_obj_set_style_pad_all(card, 8, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        ui_home_labels[i] = ui_label(card, "...", 14, UI_TEXT);
        lv_obj_center(ui_home_labels[i]);
    }
    home_refresh(NULL);
    ui_home_timer = lv_timer_create(home_refresh, 1000, NULL);
    if (!ui_home_timer) ESP_LOGW(TAG, "home refresh timer not created");
}
