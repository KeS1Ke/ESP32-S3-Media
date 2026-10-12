#include "ui_priv.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "plan_monitor.h"

static const char *TAG_PLANS = "box3_plans";

/* Right-side summary for the OpenCode Go row: percent / No key / Offline. */
static void plans_summary(char *out, size_t cap)
{
    out[0] = '\0';
    usage_snapshot_t snap;
    int64_t fetched = 0;
    const bool has_cache = usage_store_load_cache(PLAN_ID_OPENCODE_GO, &snap, &fetched) == ESP_OK;
    const bool has_key = usage_store_has_key(PLAN_ID_OPENCODE_GO);

    if (has_cache) {
        /* Prefer rolling % as the list teaser. */
        int pct = snap.rolling.percent;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        snprintf(out, cap, "%d%%", pct);
        return;
    }
    if (!has_key) {
        snprintf(out, cap, "No key");
        return;
    }
    /* Key present but no cache and this branch has no Wi-Fi STA API yet. */
    snprintf(out, cap, "Offline");
}

static void open_usage_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    (void)event;
    ui_page = PAGE_USAGE;
    ESP_LOGI(TAG_PLANS, "Open OpenCode Go usage");
    ui_rebuild_requested = true;
}

void ui_create_plans(void)
{
    /* Shell still needs K0: PAGE_PLANS → PAGE_MENU (萨尼娅 key map). */
    ui_page_header("Plans");

    const int margin = UI_MARGIN;
    const int top = UI_HEADER_H + 8;
    const int content_w = ui_screen_w - 2 * margin;
    const int row_h = 48;

    char summary[24];
    plans_summary(summary, sizeof(summary));

    /* Hairline list row: OpenCode Go ›  — first (only) registered plan. */
    lv_obj_t *row = lv_obj_create(ui_root);
    lv_obj_set_size(row, content_w, row_h);
    lv_obj_set_pos(row, margin, top);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_style_radius(row, 0, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, open_usage_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = ui_label(row, "OpenCode Go", 14, UI_TEXT);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 0, -6);
    lv_obj_t *chev = ui_label(row, ">", 14, UI_TEXT_MUTED);
    lv_obj_align(chev, LV_ALIGN_LEFT_MID, 110, -6);

    lv_obj_t *right = ui_label(row, summary, 14,
                               (summary[0] == 'N' || summary[0] == 'O') ? UI_TEXT_MUTED : UI_TEXT);
    lv_obj_set_width(right, content_w / 2);
    lv_label_set_long_mode(right, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(right, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(right, LV_ALIGN_RIGHT_MID, 0, -6);

    lv_obj_t *hint = ui_label(row, "Usage windows", 14, UI_TEXT_MUTED);
    lv_obj_align(hint, LV_ALIGN_LEFT_MID, 0, 12);

    lv_obj_t *div = ui_hairline(ui_root, content_w);
    lv_obj_set_pos(div, margin, top + row_h);

    ui_entrance(row, 0, 40);
    ui_entrance(div, 0, 60);
}
