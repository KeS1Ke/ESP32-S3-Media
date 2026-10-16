#include "ui_priv.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "plan_monitor.h"

/* Widget pointers — page-local; cleared on rebuild via lv_obj_clean. */
static lv_obj_t *s_status;
static lv_obj_t *s_pct[3];
static lv_obj_t *s_bar[3];
static lv_obj_t *s_reset[3];
static lv_obj_t *s_toast;
static usage_snapshot_t s_snap;
static bool s_have_snap;
static int64_t s_last_refresh_us;

static const char *win_title[3] = {"Rolling (5h)", "Weekly", "Monthly"};

/* usage_store_* come from components/plan_monitor/src/usage_store.c (NVS). The
 * host simulator that used to provide a second implementation was removed from
 * the repository in 8a9f1cb; this file now only ever links the device one. */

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
        if (!s_have_snap || win_at(&s_snap, i)->status == USAGE_WIN_UNKNOWN) {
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

static lv_timer_t *s_timer;
static uint32_t s_seen_seq;
static bool s_seen_busy;

static void usage_tick(lv_timer_t *timer)
{
    (void)timer;
    plan_monitor_info_t info;
    plan_monitor_info(&info);
    if (info.seq == s_seen_seq && info.busy == s_seen_busy) return;
    s_seen_seq = info.seq;
    s_seen_busy = info.busy;
    s_snap = info.snapshot;
    s_have_snap = info.has_snapshot;
    paint_windows();
    const char *status = "Offline";
    if (info.busy) status = "Refreshing...";
    else if (!info.has_key) status = "No key";
    else if (info.result == OPENCODE_GO_OK) status = "Online - updated";
    else if (info.result == OPENCODE_GO_AUTH) status = "Auth failed";
    else if (info.result == OPENCODE_GO_FORBIDDEN) status = "Forbidden";
    else if (info.has_snapshot) status = "Offline - cache";
    paint_status(status);
}

static void usage_delete(lv_event_t *event)
{
    (void)event;
    if (s_timer) lv_timer_delete(s_timer);
    s_timer = NULL;
    s_status = s_toast = NULL;
    memset(s_pct, 0, sizeof(s_pct));
    memset(s_bar, 0, sizeof(s_bar));
    memset(s_reset, 0, sizeof(s_reset));
}

static void refresh_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    int64_t now = esp_timer_get_time();
    if (s_last_refresh_us && now - s_last_refresh_us < 5000000LL) {
        set_toast("Wait 5s..."); return;
    }
    if (plan_monitor_refresh() == ESP_OK) {
        s_last_refresh_us = now;
        set_toast("");
        usage_tick(NULL);
    }
}

static void set_key_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    /* Set key promises "the old token stops working". A plain PROV_START would
       only extend the countdown while the AP is already up (same session), so
       ask for a session update instead; it runs on the wifi worker. */
    if (wifi_request(WIFI_CMD_PROV_NEW_SESSION) != ESP_OK) { set_toast("Wi-Fi not ready"); return; }
    ui_page = PAGE_WIFI;
    ui_rebuild_requested = true;
}

static void clear_key_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    if (plan_monitor_clear_key() == ESP_OK) { set_toast("Clearing..."); usage_tick(NULL); }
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

        ui_entrance(t, 40 + i * 20);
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
    lv_obj_set_size(foot, content_w, lv_font_montserrat_14.line_height);
    lv_label_set_long_mode(foot, LV_LABEL_LONG_DOT);
    lv_obj_align(foot, LV_ALIGN_BOTTOM_LEFT, margin, portrait ? -10 : -8);

    /* Snapshot first, then enqueue: network waits never run on LVGL. */
    lv_obj_t *lifetime = lv_obj_create(ui_root);
    lv_obj_remove_style_all(lifetime);
    lv_obj_set_size(lifetime, 0, 0);
    lv_obj_clear_flag(lifetime, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(lifetime, usage_delete, LV_EVENT_DELETE, NULL);
    s_seen_seq = UINT32_MAX;
    usage_tick(NULL);
    (void)plan_monitor_refresh();
    s_timer = lv_timer_create(usage_tick, 200, NULL);

    ui_entrance(s_status, 30);
    ui_entrance(refresh, 120);
}
