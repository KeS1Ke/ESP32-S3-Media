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
    for (int i = 0; i < 4; ++i) {
        if (!ui_home_labels[i] || !ui_home_titles[i]) return;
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
        char *newline = strchr(text[i], '\n');
        if (!newline) continue;
        *newline = '\0';
        const char *title = text[i];
        const char *value = newline + 1;
        const char *current_title = lv_label_get_text(ui_home_titles[i]);
        if (!current_title || strcmp(current_title, title) != 0) lv_label_set_text(ui_home_titles[i], title);
        const char *current = lv_label_get_text(ui_home_labels[i]);
        if (!current || strcmp(current, value) != 0) lv_label_set_text(ui_home_labels[i], value);
    }
}

void ui_create_home(void)
{
    if (ui_home_timer) {
        lv_timer_delete(ui_home_timer);
        ui_home_timer = NULL;
    }
    ui_page_header("Home");
    const bool portrait = ui_screen_h > ui_screen_w;
    /* Generous gaps; four flat status panels, no pip / outline / shadow stack. */
    const int margin = 16;
    const int gap = 12;
    const int top = 56;
    const int card_w = portrait ? ui_screen_w - 2 * margin : (ui_screen_w - 2 * margin - gap) / 2;
    const int avail_h = ui_screen_h - top - margin;
    const int rows = portrait ? 4 : 2;
    const int card_h = (avail_h - (rows - 1) * gap) / rows;
    for (int i = 0; i < 4; ++i) {
        const int col = portrait ? 0 : i % 2;
        const int row = portrait ? i : i / 2;
        lv_obj_t *card = ui_card(ui_root, card_w, card_h);
        lv_obj_set_pos(card, margin + col * (card_w + gap), top + row * (card_h + gap));
        ui_home_titles[i] = ui_label(card, "...", 14, UI_TEXT_MUTED);
        lv_obj_align(ui_home_titles[i], LV_ALIGN_TOP_LEFT, 0, 0);
        ui_home_labels[i] = ui_label(card, "...", 14, UI_TEXT);
        lv_obj_align(ui_home_labels[i], LV_ALIGN_BOTTOM_LEFT, 0, 0);
        ui_entrance(card, 0, 40 + i * 35);
    }
    home_refresh(NULL);
    ui_home_timer = lv_timer_create(home_refresh, 1000, NULL);
    if (!ui_home_timer) ESP_LOGW(TAG, "home refresh timer not created");
}
