#include "ui_priv.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "plan_monitor.h"

static const char *TAG_USAGE = "box3_usage";

/* Widget pointers — page-local; cleared on rebuild via lv_obj_clean. */
static lv_obj_t *s_status;
static lv_obj_t *s_pct[3];
static lv_obj_t *s_bar[3];
static lv_obj_t *s_reset[3];
static lv_obj_t *s_toast;
static usage_snapshot_t s_snap;
static bool s_have_snap;
static int64_t s_fetched_unix;
static opencode_go_result_t s_last_result = OPENCODE_GO_HTTP;
static int64_t s_last_refresh_us;

static const char *win_title[3] = {"Rolling (5h)", "Weekly", "Monthly"};

/* Host usage_store_* : simulator/host/host_usage_store.c (strong).
 * Device: components/plan_monitor/src/usage_store.c (NVS). */

static usage_window_t *win_at(usage_snapshot_t *s, int i)
{
    if (i == 0) return &s->rolling;
    if (i == 1) return &s->weekly;
    return &s->monthly;
}

static void paint_windows(void)
{
    for (int i = 0; i < 3; ++i) {
        if (!s_pct[i] || !s_bar[i] || !s_reset[i]) continue;
        if (!s_have_snap) {
            ui_set_text(s_pct[i], "--");
            lv_bar_set_value(s_bar[i], 0, LV_ANIM_OFF);
            ui_set_text(s_reset[i], "—");
            continue;
        }
        usage_window_t *w = win_at(&s_snap, i);
        int pct = w->percent;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        char buf[16];
        snprintf(buf, sizeof(buf), "%d%%", pct);
        ui_set_text(s_pct[i], buf);
        lv_bar_set_value(s_bar[i], pct, LV_ANIM_OFF);
        /* Soft warn tint on the indicator when high. */
        uint32_t col = UI_ACCENT;
        if (i == 0 && pct >= 90) col = 0xC62828;
        else if (i == 0 && pct >= 70) col = 0xEF6C00;
        else if (i == 1 && pct >= 90) col = 0xC62828;
        else if (i == 1 && pct >= 75) col = 0xEF6C00;
        else if (i == 2 && pct >= 95) col = 0xC62828;
        else if (i == 2 && pct >= 80) col = 0xEF6C00;
        lv_obj_set_style_bg_color(s_bar[i], lv_color_hex(col), LV_PART_INDICATOR);
        if (w->resets_at[0])
            ui_set_text(s_reset[i], w->resets_at);
        else
            ui_set_text(s_reset[i], "—");
    }
}

static void paint_status(const char *line)
{
    if (s_status) ui_set_text(s_status, line);
}

static void set_toast(const char *msg)
{
    if (s_toast) ui_set_text(s_toast, msg ? msg : "");
}

static void load_cache_into_ui(void)
{
    usage_snapshot_t snap;
    int64_t fetched = 0;
    if (usage_store_load_cache(PLAN_ID_OPENCODE_GO, &snap, &fetched) == ESP_OK) {
        s_snap = snap;
        s_have_snap = true;
        s_fetched_unix = fetched;
    } else {
        s_have_snap = false;
        s_fetched_unix = 0;
        memset(&s_snap, 0, sizeof(s_snap));
    }
}

/* No wifi_* on this tip — treat network as unavailable unless a fetch succeeds. */
static void apply_status_after_paint(bool tried_fetch, opencode_go_result_t res)
{
    if (!usage_store_has_key(PLAN_ID_OPENCODE_GO)) {
        paint_status("No key");
        return;
    }
    if (tried_fetch && res == OPENCODE_GO_OK) {
        paint_status("Online - updated");
        return;
    }
    if (tried_fetch && res == OPENCODE_GO_AUTH) {
        paint_status("Auth failed");
        return;
    }
    if (tried_fetch && res == OPENCODE_GO_FORBIDDEN) {
        paint_status("Forbidden");
        return;
    }
    if (s_have_snap) {
        paint_status("Offline - cache");
        return;
    }
    paint_status("Offline");
}

static bool do_fetch(void)
{
    if (!usage_store_has_key(PLAN_ID_OPENCODE_GO)) {
        s_last_result = OPENCODE_GO_NO_KEY;
        return false;
    }
    char key[USAGE_API_KEY_MAX + 1];
    if (usage_store_get_key(PLAN_ID_OPENCODE_GO, key, sizeof(key)) != ESP_OK) {
        plan_monitor_secure_zero(key, sizeof(key));
        s_last_result = OPENCODE_GO_NO_KEY;
        return false;
    }
    usage_snapshot_t snap;
    opencode_go_result_t res = OPENCODE_GO_HTTP;
    esp_err_t err = opencode_go_fetch(key, &snap, 0, &res);
    plan_monitor_secure_zero(key, sizeof(key));
    s_last_result = res;
    s_last_refresh_us = esp_timer_get_time();
    if (err == ESP_OK && res == OPENCODE_GO_OK) {
        s_snap = snap;
        s_have_snap = true;
        s_fetched_unix = (int64_t)(esp_timer_get_time() / 1000000LL);
        (void)usage_store_save_cache(PLAN_ID_OPENCODE_GO, &s_snap, s_fetched_unix);
        ESP_LOGI(TAG_USAGE, "plan=opencode_go ui fetch ok rolling=%d weekly=%d monthly=%d",
                 s_snap.rolling.percent, s_snap.weekly.percent, s_snap.monthly.percent);
        return true;
    }
    /* Keep prior cache; never log key. */
    ESP_LOGW(TAG_USAGE, "plan=opencode_go ui fetch failed result=%d", (int)res);
    return false;
}

static void refresh_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    const int64_t now = esp_timer_get_time();
    if (s_last_refresh_us && (now - s_last_refresh_us) < 5000000LL) {
        set_toast("Wait 5s…");
        return;
    }
    if (!usage_store_has_key(PLAN_ID_OPENCODE_GO)) {
        set_toast("No key");
        apply_status_after_paint(false, OPENCODE_GO_NO_KEY);
        paint_windows();
        return;
    }
    set_toast("Refreshing…");
    bool ok = do_fetch();
    paint_windows();
    apply_status_after_paint(true, s_last_result);
    set_toast(ok ? "Updated" : (s_have_snap ? "Offline - kept cache" : "Offline"));
}

static void set_key_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    /* SoftAP portal not on this tip — no invented keyboard / portal. */
    set_toast("Key via SoftAP (TODO)");
    paint_status(usage_store_has_key(PLAN_ID_OPENCODE_GO) ? "Key on device" : "No key");
}

static void clear_key_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    (void)usage_store_clear_key(PLAN_ID_OPENCODE_GO);
    s_have_snap = false;
    memset(&s_snap, 0, sizeof(s_snap));
    paint_windows();
    paint_status("No key");
    set_toast("Key cleared");
    ESP_LOGI(TAG_USAGE, "plan=opencode_go key cleared");
}

static void style_bar(lv_obj_t *bar)
{
    lv_obj_set_style_bg_color(bar, lv_color_hex(UI_PANEL_DEEP), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, 2, LV_PART_INDICATOR);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_bar_set_range(bar, 0, 100);
}

void ui_create_usage(void)
{
    /* Shell K0: PAGE_USAGE → PAGE_PLANS (wired in ui_shell.c). */
    ui_page_header("OpenCode Go");

    const int margin = UI_MARGIN;
    const int top = UI_HEADER_H + 4;
    const int content_w = ui_screen_w - 2 * margin;
    const bool portrait = ui_screen_h > ui_screen_w;

    s_status = ui_label(ui_root, "…", 14, UI_TEXT_MUTED);
    lv_obj_align(s_status, LV_ALIGN_TOP_LEFT, margin, top);
    lv_obj_set_width(s_status, content_w);
    lv_label_set_long_mode(s_status, LV_LABEL_LONG_DOT);

    const int win_top = top + 22;
    /* Landscape 320x240: title+pct+bar only (no resetsAt row). win_h=28 →
     * rows end at 162; btn_y=-28 → button top 182 → ~20px gap. Portrait keeps
     * full ISO resetsAt under each window. */
    const int win_h = portrait ? 48 : 28;
    const int title_dy = portrait ? 4 : 2;
    const int bar_dy = portrait ? 22 : 16;
    const int reset_dy = 30; /* portrait only */
    for (int i = 0; i < 3; ++i) {
        const int y = win_top + i * win_h;
        if (i > 0) {
            lv_obj_t *div = ui_hairline(ui_root, content_w);
            lv_obj_set_pos(div, margin, y);
        }
        lv_obj_t *t = ui_label(ui_root, win_title[i], 14, UI_TEXT_MUTED);
        lv_obj_align(t, LV_ALIGN_TOP_LEFT, margin, y + title_dy);

        s_pct[i] = ui_label(ui_root, "--", 14, UI_TEXT);
        lv_obj_align(s_pct[i], LV_ALIGN_TOP_RIGHT, -margin, y + title_dy);

        s_bar[i] = lv_bar_create(ui_root);
        lv_obj_set_size(s_bar[i], content_w, 6);
        lv_obj_set_pos(s_bar[i], margin, y + bar_dy);
        style_bar(s_bar[i]);

        s_reset[i] = ui_label(ui_root, "—", 14, UI_TEXT_MUTED);
        lv_obj_set_width(s_reset[i], content_w);
        lv_label_set_long_mode(s_reset[i], LV_LABEL_LONG_DOT);
        if (portrait) {
            lv_obj_align(s_reset[i], LV_ALIGN_TOP_LEFT, margin, y + reset_dy);
        } else {
            /* Landscape: hide resetsAt so rows stay title/pct/bar only. */
            lv_obj_add_flag(s_reset[i], LV_OBJ_FLAG_HIDDEN);
        }

        ui_entrance(t, 0, 40 + i * 20);
    }

    /* Landscape: buttons near bottom; last bar ends ~162, button top ~182. */
    const int btn_y = portrait ? -52 : -28;
    const int btn_w = (content_w - 16) / 3;
    lv_obj_t *refresh = ui_button_primary(ui_root, "Refresh", btn_w, 30);
    lv_obj_align(refresh, LV_ALIGN_BOTTOM_LEFT, margin, btn_y);
    lv_obj_add_event_cb(refresh, refresh_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *set_key = ui_button(ui_root, "Set key", btn_w, 30);
    lv_obj_align(set_key, LV_ALIGN_BOTTOM_MID, 0, btn_y);
    lv_obj_add_event_cb(set_key, set_key_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *clear_key = ui_button(ui_root, "Clear", btn_w, 30);
    lv_obj_align(clear_key, LV_ALIGN_BOTTOM_RIGHT, -margin, btn_y);
    lv_obj_add_event_cb(clear_key, clear_key_event, LV_EVENT_CLICKED, NULL);

    s_toast = ui_label(ui_root, "", 14, UI_TEXT_MUTED);
    lv_obj_set_width(s_toast, content_w);
    lv_label_set_long_mode(s_toast, LV_LABEL_LONG_DOT);
    /* Toast sits in the gap above the 30px button row; empty most of the time. */
    const int toast_y = portrait ? (btn_y - 18) : (btn_y - 22);
    lv_obj_align(s_toast, LV_ALIGN_BOTTOM_LEFT, margin, toast_y);

    lv_obj_t *foot = ui_label(ui_root, "Key stored on device - never shown in full", 14, UI_TEXT_MUTED);
    lv_obj_set_width(foot, content_w);
    lv_label_set_long_mode(foot, LV_LABEL_LONG_DOT);
    lv_obj_align(foot, LV_ALIGN_BOTTOM_LEFT, margin, portrait ? -10 : -8);

    /* Enter: paint cache first; if has_key try fetch (STA may fail → keep cache). */
    (void)usage_store_init();
    load_cache_into_ui();
    paint_windows();
    bool tried = false;
    if (usage_store_has_key(PLAN_ID_OPENCODE_GO)) {
        tried = true;
        (void)do_fetch();
        paint_windows();
    }
    apply_status_after_paint(tried, s_last_result);

    ui_entrance(s_status, 0, 30);
    ui_entrance(refresh, 0, 120);
}

