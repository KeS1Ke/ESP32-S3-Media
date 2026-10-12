/* Wi-Fi page (PAGE_WIFI) + status-bar Wi-Fi glyph.
 *
 * Coded strictly against the frozen wifi.h v1.0 (ESP32-BOX3-wifi-design.md §2).
 * The UI only polls wifi_get_status()/wifi_status_seq() from LVGL timers; no
 * callbacks cross into LVGL from the Wi-Fi task.
 *
 * Passwords: the textarea is in password mode (masked), the buffer is wiped
 * after wifi_connect(), and nothing here ever logs or displays it.
 *
 * Key hooks for ui_shell (萨尼娅): ui_wifi_key_next/prev/confirm/back. */
#include <string.h>
#include <stdio.h>

#include "ui_priv.h"
#include "wifi.h"
#include "esp_log.h"

static const char *TAG = "box3_wifi_ui";

/* ---- Weak fallbacks: used only until components/wifi (or host_wifi.c) links
 *      in; strong definitions there override these. ---- */
__attribute__((weak)) esp_err_t wifi_set_enabled(bool on) { (void)on; return ESP_FAIL; }
__attribute__((weak)) esp_err_t wifi_scan_start(void) { return ESP_FAIL; }
__attribute__((weak)) int wifi_scan_results(wifi_ap_t *out, int max) { (void)out; (void)max; return 0; }
__attribute__((weak)) esp_err_t wifi_connect(const char *s, const char *p, bool save)
{ (void)s; (void)p; (void)save; return ESP_FAIL; }
__attribute__((weak)) esp_err_t wifi_forget(void) { return ESP_FAIL; }
__attribute__((weak)) void wifi_get_status(wifi_status_t *out)
{ memset(out, 0, sizeof(*out)); out->state = WIFI_ST_OFF; }
__attribute__((weak)) uint32_t wifi_status_seq(void) { return 0; }

/* status.ip is network byte order (esp_ip4_addr_t.addr): first octet in the
 * low byte. Same extraction as esp_netif's IP2STR, local so the sim builds. */
#ifndef IP2STR
#define IP2STR(ipaddr) ((int)((ipaddr) & 0xff)), ((int)(((ipaddr) >> 8) & 0xff)), \
                       ((int)(((ipaddr) >> 16) & 0xff)), ((int)(((ipaddr) >> 24) & 0xff))
#define UI_WIFI_IP_U32(ip) (ip)
#else
#define UI_WIFI_IP_U32(ip) (&(esp_ip4_addr_t){ .addr = (ip) })
#endif

#define WIFI_UI_MAX_AP 20
#define WIFI_POLL_MS 250

static wifi_ap_t s_aps[WIFI_UI_MAX_AP];
static int s_ap_count;
static int s_sel = -1;                 /* focused list row (keys) */
static char s_pending_ssid[33];
static uint32_t s_seen_seq = UINT32_MAX;

static lv_obj_t *s_switch, *s_status, *s_list, *s_forget, *s_scan;
static lv_obj_t *s_kb_panel, *s_ta, *s_kb;
static lv_timer_t *s_timer;

static const char *state_text(const wifi_status_t *st)
{
    switch (st->state) {
    case WIFI_ST_OFF: return "Off";
    case WIFI_ST_IDLE: return "Not connected";
    case WIFI_ST_SCANNING: return "Scanning...";
    case WIFI_ST_CONNECTING: return "Connecting...";
    case WIFI_ST_CONNECTED: return "Connected";
    case WIFI_ST_FAILED: return "Connection failed";
    }
    return "";
}

/* 0 = no signal, 1..3 bars. */
static int rssi_bars(int8_t rssi)
{
    if (rssi >= -60) return 3;
    if (rssi >= -72) return 2;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Status-bar glyph: three code-drawn bars (no font/asset dependency).  */
/* ------------------------------------------------------------------ */
typedef struct { lv_obj_t *bars[3]; lv_obj_t *slash; lv_timer_t *timer; uint32_t seq; int blink; } sb_icon_t;

static void sb_paint(sb_icon_t *ic)
{
    wifi_status_t st;
    wifi_get_status(&st);
    int lit = 0;
    bool off = st.state == WIFI_ST_OFF || st.state == WIFI_ST_IDLE || st.state == WIFI_ST_FAILED;
    if (st.state == WIFI_ST_CONNECTED) lit = rssi_bars(st.rssi);
    else if (st.state == WIFI_ST_CONNECTING || st.state == WIFI_ST_SCANNING) lit = 1 + (ic->blink++ % 3);
    for (int i = 0; i < 3; i++) {
        lv_obj_set_style_bg_color(ic->bars[i], lv_color_hex(i < lit ? UI_TEXT : UI_DIVIDER), 0);
    }
    if (off) lv_obj_clear_flag(ic->slash, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(ic->slash, LV_OBJ_FLAG_HIDDEN);
}

static void sb_tick(lv_timer_t *t)
{
    sb_icon_t *ic = lv_timer_get_user_data(t);
    wifi_status_t st;
    wifi_get_status(&st);
    uint32_t seq = wifi_status_seq();
    bool anim = st.state == WIFI_ST_CONNECTING || st.state == WIFI_ST_SCANNING;
    if (seq == ic->seq && !anim) return;
    ic->seq = seq;
    sb_paint(ic);
}

static void sb_delete(lv_event_t *e)
{
    sb_icon_t *ic = lv_event_get_user_data(e);
    if (ic->timer) lv_timer_delete(ic->timer);
    lv_free(ic);
}

lv_obj_t *ui_wifi_status_icon_create(lv_obj_t *parent)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 18, 14);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    sb_icon_t *ic = lv_malloc(sizeof(*ic));
    memset(ic, 0, sizeof(*ic));
    ic->seq = UINT32_MAX;
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = lv_obj_create(box);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 4, 5 + i * 4);
        lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, i * 6, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(b, 1, 0);
        ic->bars[i] = b;
    }
    ic->slash = lv_obj_create(box);
    lv_obj_remove_style_all(ic->slash);
    lv_obj_set_size(ic->slash, 22, 2);
    lv_obj_center(ic->slash);
    lv_obj_set_style_transform_rotation(ic->slash, -450, 0);
    lv_obj_set_style_transform_pivot_x(ic->slash, 11, 0);
    lv_obj_set_style_transform_pivot_y(ic->slash, 1, 0);
    lv_obj_set_style_bg_color(ic->slash, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_bg_opa(ic->slash, LV_OPA_COVER, 0);
    sb_paint(ic);
    ic->timer = lv_timer_create(sb_tick, 400, ic);
    lv_obj_add_event_cb(box, sb_delete, LV_EVENT_DELETE, ic);
    return box;
}

/* ------------------------------------------------------------------ */
/* Wi-Fi page                                                          */
/* ------------------------------------------------------------------ */
static void kb_close(void)
{
    if (s_ta) lv_textarea_set_text(s_ta, "");   /* wipe masked buffer */
    if (s_kb_panel) lv_obj_delete(s_kb_panel);
    s_kb_panel = s_ta = s_kb = NULL;
    memset(s_pending_ssid, 0, sizeof(s_pending_ssid));
}

static void kb_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) {
        const char *pass = lv_textarea_get_text(s_ta);
        ESP_LOGI(TAG, "Connect to \"%s\" (password hidden)", s_pending_ssid);
        if (wifi_connect(s_pending_ssid, pass, true) != ESP_OK) ESP_LOGW(TAG, "wifi_connect rejected");
        kb_close();
    } else if (code == LV_EVENT_CANCEL) {
        kb_close();
    }
}

static void kb_open(const char *ssid)
{
    kb_close();
    strncpy(s_pending_ssid, ssid, sizeof(s_pending_ssid) - 1);
    s_kb_panel = lv_obj_create(ui_root);
    lv_obj_remove_style_all(s_kb_panel);
    lv_obj_set_size(s_kb_panel, ui_screen_w, ui_screen_h);
    lv_obj_set_style_bg_color(s_kb_panel, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_bg_opa(s_kb_panel, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_kb_panel, LV_OBJ_FLAG_SCROLLABLE);

    char title[48];
    snprintf(title, sizeof(title), "Password: %s", ssid);
    lv_obj_t *t = ui_label(s_kb_panel, title, 14, UI_TEXT);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 8, 6);

    s_ta = lv_textarea_create(s_kb_panel);
    lv_textarea_set_one_line(s_ta, true);
    lv_textarea_set_password_mode(s_ta, true);
    lv_textarea_set_max_length(s_ta, 64);
    lv_textarea_set_placeholder_text(s_ta, "password");
    lv_obj_set_width(s_ta, ui_screen_w - 16);
    lv_obj_align(s_ta, LV_ALIGN_TOP_MID, 0, 26);

    s_kb = lv_keyboard_create(s_kb_panel);
    lv_obj_set_size(s_kb, ui_screen_w, ui_screen_h - 72);
    lv_obj_align(s_kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(s_kb, s_ta);
    lv_obj_add_event_cb(s_kb, kb_event, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_kb, kb_event, LV_EVENT_CANCEL, NULL);
}

static void pick_ap(int i)
{
    if (i < 0 || i >= s_ap_count) return;
    if (s_aps[i].secure) kb_open(s_aps[i].ssid);
    else {
        ESP_LOGI(TAG, "Connect to open \"%s\"", s_aps[i].ssid);
        wifi_connect(s_aps[i].ssid, "", true);
    }
}

static void row_event(lv_event_t *e)
{
    s_sel = (int)(intptr_t)lv_event_get_user_data(e);
    pick_ap(s_sel);
}

static void list_focus(void)
{
    if (!s_list) return;
    uint32_t n = lv_obj_get_child_count(s_list);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *r = lv_obj_get_child(s_list, (int32_t)i);
        if ((int)i == s_sel) {
            lv_obj_add_state(r, LV_STATE_FOCUSED);
            lv_obj_scroll_to_view(r, LV_ANIM_ON);
        } else lv_obj_remove_state(r, LV_STATE_FOCUSED);
    }
}

static void list_rebuild(void)
{
    if (!s_list) return;
    lv_obj_clean(s_list);
    s_ap_count = wifi_scan_results(s_aps, WIFI_UI_MAX_AP);
    if (s_ap_count < 0) s_ap_count = 0;
    if (s_sel >= s_ap_count) s_sel = s_ap_count - 1;
    for (int i = 0; i < s_ap_count; i++) {
        char txt[64];
        snprintf(txt, sizeof(txt), "%s%s  %s", s_aps[i].secure ? LV_SYMBOL_EYE_CLOSE " " : "",
                 s_aps[i].ssid, rssi_bars(s_aps[i].rssi) == 3 ? "|||" : rssi_bars(s_aps[i].rssi) == 2 ? "||" : "|");
        lv_obj_t *r = lv_list_add_button(s_list, NULL, txt);
        lv_obj_set_style_bg_color(r, lv_color_hex(UI_PANEL_DEEP), LV_STATE_FOCUSED);
        lv_obj_add_event_cb(r, row_event, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    list_focus();
}

static void page_refresh(void)
{
    wifi_status_t st;
    wifi_get_status(&st);
    char buf[96];
    if (st.state == WIFI_ST_CONNECTED && st.ip)
        snprintf(buf, sizeof(buf), "%s  %s  %d.%d.%d.%d", state_text(&st), st.ssid,
                 IP2STR(UI_WIFI_IP_U32(st.ip)));
    else if (st.state == WIFI_ST_CONNECTED || st.state == WIFI_ST_CONNECTING)
        snprintf(buf, sizeof(buf), "%s  %s", state_text(&st), st.ssid);
    else snprintf(buf, sizeof(buf), "%s", state_text(&st));
    ui_set_text(s_status, buf);
    bool on = st.state != WIFI_ST_OFF;
    if (on != lv_obj_has_state(s_switch, LV_STATE_CHECKED)) {
        if (on) lv_obj_add_state(s_switch, LV_STATE_CHECKED);
        else lv_obj_remove_state(s_switch, LV_STATE_CHECKED);
    }
    if (st.state == WIFI_ST_CONNECTED) lv_obj_remove_state(s_forget, LV_STATE_DISABLED);
    else lv_obj_add_state(s_forget, LV_STATE_DISABLED);
    if (on) lv_obj_remove_state(s_scan, LV_STATE_DISABLED);
    else lv_obj_add_state(s_scan, LV_STATE_DISABLED);
    if (st.state != WIFI_ST_SCANNING) list_rebuild();
}

static void page_tick(lv_timer_t *t)
{
    (void)t;
    if (ui_page != PAGE_WIFI || !s_status) return;
    uint32_t seq = wifi_status_seq();
    if (seq == s_seen_seq) return;
    s_seen_seq = seq;
    page_refresh();
}

static void switch_event(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    ESP_LOGI(TAG, "Wi-Fi %s", on ? "on" : "off");
    wifi_set_enabled(on);
    if (on) wifi_scan_start();
}

static void scan_event(lv_event_t *e) { (void)e; wifi_scan_start(); }

static void forget_event(lv_event_t *e)
{
    (void)e;
    ESP_LOGI(TAG, "Forget network");
    wifi_forget();
}

static void page_delete(lv_event_t *e)
{
    (void)e;
    if (s_timer) lv_timer_delete(s_timer);
    s_timer = NULL;
    s_switch = s_status = s_list = s_forget = s_scan = NULL;
    s_kb_panel = s_ta = s_kb = NULL;
    memset(s_pending_ssid, 0, sizeof(s_pending_ssid));
}

void ui_create_wifi(void)
{
    ui_page_header("Wi-Fi");
    const int m = UI_MARGIN, top = UI_HEADER_H + 4;

    lv_obj_t *holder = lv_obj_create(ui_root);   /* lifetime anchor for cleanup */
    lv_obj_remove_style_all(holder);
    lv_obj_set_size(holder, 0, 0);
    lv_obj_add_event_cb(holder, page_delete, LV_EVENT_DELETE, NULL);

    s_status = ui_label(ui_root, "", 14, UI_TEXT_DIM);
    lv_obj_align(s_status, LV_ALIGN_TOP_LEFT, m, top + 8);
    lv_label_set_long_mode(s_status, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_status, ui_screen_w - 2 * m - 60);

    s_switch = lv_switch_create(ui_root);
    lv_obj_set_size(s_switch, 48, 26);
    lv_obj_align(s_switch, LV_ALIGN_TOP_RIGHT, -m, top + 4);
    lv_obj_set_style_bg_color(s_switch, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(s_switch, switch_event, LV_EVENT_VALUE_CHANGED, NULL);

    s_list = lv_list_create(ui_root);
    lv_obj_set_size(s_list, ui_screen_w - 2 * m, ui_screen_h - top - 36 - 44);
    lv_obj_align(s_list, LV_ALIGN_TOP_MID, 0, top + 36);

    s_scan = ui_button(ui_root, LV_SYMBOL_REFRESH " Scan", 96, 32);
    lv_obj_align(s_scan, LV_ALIGN_BOTTOM_LEFT, m, -6);
    lv_obj_add_event_cb(s_scan, scan_event, LV_EVENT_CLICKED, NULL);

    s_forget = ui_button(ui_root, "Forget", 96, 32);
    lv_obj_align(s_forget, LV_ALIGN_BOTTOM_RIGHT, -m, -6);
    lv_obj_add_event_cb(s_forget, forget_event, LV_EVENT_CLICKED, NULL);

    s_sel = -1;
    s_seen_seq = UINT32_MAX;
    page_refresh();
    wifi_status_t st;
    wifi_get_status(&st);
    if (st.state != WIFI_ST_OFF) wifi_scan_start();
    s_timer = lv_timer_create(page_tick, WIFI_POLL_MS, NULL);
}

/* ---- Key hooks for ui_shell (萨尼娅): K1/K2 move, K0 short confirm, long back. */
bool ui_wifi_keyboard_open(void) { return s_kb_panel != NULL; }

void ui_wifi_key_next(void)
{
    if (s_kb_panel || s_ap_count == 0) return;
    s_sel = (s_sel + 1) % s_ap_count;
    list_focus();
}

void ui_wifi_key_prev(void)
{
    if (s_kb_panel || s_ap_count == 0) return;
    s_sel = s_sel <= 0 ? s_ap_count - 1 : s_sel - 1;
    list_focus();
}

void ui_wifi_key_confirm(void)
{
    if (s_kb_panel) {                      /* submit typed password */
        lv_obj_send_event(s_kb, LV_EVENT_READY, NULL);
        return;
    }
    if (s_sel >= 0) pick_ap(s_sel);
    else wifi_scan_start();
}

/* Returns true if consumed (closed keyboard); false => shell should go back. */
bool ui_wifi_key_back(void)
{
    if (s_kb_panel) { kb_close(); return true; }
    return false;
}
