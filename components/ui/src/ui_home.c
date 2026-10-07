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
    snprintf(text[1], sizeof(text[1]), "Sensor\n%s", board_accel_ready() ? "Online" : "Offline");
    snprintf(text[2], sizeof(text[2]), "Uptime\n%llu m %llu s",
             (unsigned long long)(uptime / 60), (unsigned long long)(uptime % 60));
    snprintf(text[3], sizeof(text[3]), "Storage\nSD %s · %u KB", summary,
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

    const int margin = UI_MARGIN;
    const int top = UI_HEADER_H + 4;
    const int content_w = ui_screen_w - 2 * margin;
    const bool portrait = ui_screen_h > ui_screen_w;

    /* Hero: one dominant status (display orientation), not four equal cards. */
    const int hero_h = portrait ? 72 : 64;
    lv_obj_t *hero = ui_card(ui_root, content_w, hero_h);
    lv_obj_set_pos(hero, margin, top);
    lv_obj_set_style_pad_all(hero, 10, 0);

    ui_home_titles[0] = ui_label(hero, "Display", 14, UI_TEXT_MUTED);
    lv_obj_align(ui_home_titles[0], LV_ALIGN_TOP_LEFT, 0, 0);
    ui_home_labels[0] = ui_label(hero, "...", 30, UI_TEXT);
    lv_obj_align(ui_home_labels[0], LV_ALIGN_BOTTOM_LEFT, 0, 0);
    ui_entrance(hero, 0, 40);

    /* Compact list of remaining stats with hairline dividers. */
    const int list_top = top + hero_h + 10;
    const int row_h = portrait ? 40 : 36;
    const char *placeholders[3] = {"Sensor", "Uptime", "Storage"};
    for (int i = 0; i < 3; ++i) {
        const int idx = i + 1;
        const int y = list_top + i * row_h;

        if (i > 0) {
            lv_obj_t *div = ui_hairline(ui_root, content_w);
            lv_obj_set_pos(div, margin, y);
        }

        ui_home_titles[idx] = ui_label(ui_root, placeholders[i], 14, UI_TEXT_MUTED);
        lv_obj_align(ui_home_titles[idx], LV_ALIGN_TOP_LEFT, margin, y + 8);

        ui_home_labels[idx] = ui_label(ui_root, "...", 14, UI_TEXT);
        lv_obj_set_width(ui_home_labels[idx], content_w * 3 / 5);
        lv_label_set_long_mode(ui_home_labels[idx], LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(ui_home_labels[idx], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(ui_home_labels[idx], LV_ALIGN_TOP_RIGHT, -margin, y + 8);

        ui_entrance(ui_home_titles[idx], 0, 60 + i * 30);
        ui_entrance(ui_home_labels[idx], 0, 70 + i * 30);
    }

    home_refresh(NULL);
    ui_home_timer = lv_timer_create(home_refresh, 1000, NULL);
    if (!ui_home_timer) ESP_LOGW(TAG, "home refresh timer not created");
}
