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
        /* Each card carries "Kicker\nValue": the kicker is static once written,
           only the value changes at runtime. Splitting here keeps the media
           strings exactly as the board publishes them. The timer fires every
           second but most values change slowly: skip the relayout when the
           text is unchanged. */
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
    /* The shell deletes the timer on page changes; this makes a direct rebuild
       leak-proof too. */
    if (ui_home_timer) {
        lv_timer_delete(ui_home_timer);
        ui_home_timer = NULL;
    }
    ui_page_header("Home");
    const bool portrait = ui_screen_h > ui_screen_w;
    const int margin = 14;
    const int gap = 10;
    const int card_w = portrait ? ui_screen_w - 2 * margin : (ui_screen_w - 2 * margin - gap) / 2;
    const int card_h = portrait ? 56 : 72;
    const int top = portrait ? 58 : 62;
    for (int i = 0; i < 4; ++i) {
        const int col = portrait ? 0 : i % 2;
        const int row = portrait ? i : i / 2;
        lv_obj_t *card = ui_card(ui_root, card_w, card_h);
        lv_obj_set_pos(card, margin + col * (card_w + gap), top + row * (card_h + gap));
        /* The accent pip on the card's left edge: identity without stealing
           width from the text. */
        lv_obj_t *pip = lv_obj_create(card);
        lv_obj_remove_style_all(pip);
        lv_obj_set_size(pip, 4, card_h - 28);
        lv_obj_align(pip, LV_ALIGN_LEFT_MID, 2, 0);
        lv_obj_set_style_radius(pip, 2, 0);
        lv_obj_set_style_bg_color(pip, lv_color_hex(UI_ACCENT_DEEP), 0);
        lv_obj_set_style_bg_grad_color(pip, lv_color_hex(UI_ACCENT), 0);
        lv_obj_set_style_bg_grad_dir(pip, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(pip, LV_OPA_COVER, 0);
        lv_obj_clear_flag(pip, LV_OBJ_FLAG_CLICKABLE);
        ui_home_titles[i] = ui_label(card, "...", 14, UI_TEXT_MUTED);
        lv_obj_set_style_text_letter_space(ui_home_titles[i], 1, 0);
        lv_obj_align(ui_home_titles[i], LV_ALIGN_TOP_LEFT, 12, 4);
        ui_home_labels[i] = ui_label(card, "...", 14, UI_TEXT);
        lv_obj_align(ui_home_labels[i], LV_ALIGN_BOTTOM_LEFT, 12, -4);
        ui_entrance(card, 10, 60 + i * 50);
    }
    home_refresh(NULL);
    ui_home_timer = lv_timer_create(home_refresh, 1000, NULL);
    if (!ui_home_timer) ESP_LOGW(TAG, "home refresh timer not created");
}
