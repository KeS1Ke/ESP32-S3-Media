/* Wi-Fi page (PAGE_WIFI) + status-bar Wi-Fi glyph.
 *
 * Coded strictly against the frozen wifi.h v2 (ESP32-BOX3-wifi-design.md §7, §9).
 * The UI only polls wifi_get_status()/wifi_status_seq() from LVGL timers; no
 * callbacks cross into LVGL from the Wi-Fi task.
 *
 * No on-device password entry (v2.0: SoftAP portal only). The provisioning
 * view shows AP name/password/QR from wifi_prov_get_status(); the AP password
 * is display-only (never logged, local copies wiped).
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
__attribute__((weak)) esp_err_t wifi_prov_start(void) { return ESP_FAIL; }
__attribute__((weak)) esp_err_t wifi_prov_stop(void) { return ESP_FAIL; }
__attribute__((weak)) void wifi_prov_get_status(wifi_prov_status_t *out)
{ memset(out, 0, sizeof(*out)); out->state = WIFI_PROV_OFF; }

/* status.ip is network byte order (esp_ip4_addr_t.addr): first octet in the
 * low byte. Same extraction as esp_netif's IP2STR, local so the sim builds. */
#ifndef IP2STR
#define IP2STR(ipaddr) ((int)((ipaddr) & 0xff)), ((int)(((ipaddr) >> 8) & 0xff)), \
                       ((int)(((ipaddr) >> 16) & 0xff)), ((int)(((ipaddr) >> 24) & 0xff))
#define UI_WIFI_IP_U32(ip) (ip)
#else
#define UI_WIFI_IP_U32(ip) (&(esp_ip4_addr_t){ .addr = (ip) })
#endif

#define WIFI_POLL_MS 250

static uint32_t s_seen_seq = UINT32_MAX;

static lv_obj_t *s_switch, *s_status, *s_forget;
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

static bool prov_active(wifi_prov_state_t s)
{
    return s == WIFI_PROV_WAITING || s == WIFI_PROV_CLIENT || s == WIFI_PROV_CONNECTING ||
           s == WIFI_PROV_FAILED;   /* FAILED: AP stays open for retry (design §2.5) */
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
    wifi_prov_status_t ps;
    wifi_prov_get_status(&ps);
    bool prov = prov_active(ps.state);
    memset(ps.ap_pass, 0, sizeof(ps.ap_pass));          /* display-only, never kept */
    if (prov) {                                          /* hotspot: blinking accent bars */
        bool on = (ic->blink++ & 1) == 0;
        for (int i = 0; i < 3; i++)
            lv_obj_set_style_bg_color(ic->bars[i], lv_color_hex(on ? UI_ACCENT : UI_DIVIDER), 0);
        lv_obj_add_flag(ic->slash, LV_OBJ_FLAG_HIDDEN);
        return;
    }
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
    wifi_prov_status_t ps;
    wifi_prov_get_status(&ps);
    memset(ps.ap_pass, 0, sizeof(ps.ap_pass));
    bool anim = st.state == WIFI_ST_CONNECTING || st.state == WIFI_ST_SCANNING || prov_active(ps.state);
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
/* Wi-Fi page (design §9): normal view or provisioning view.            */
/* The AP password is copied from wifi_prov_get_status() into the label */
/* (display only); the local snapshot is wiped. Never logged.           */
/* ------------------------------------------------------------------ */
enum { SEL_SETUP, SEL_FORGET };

static lv_obj_t *s_normal, *s_prov;                 /* view containers */
static lv_obj_t *s_setup, *s_hint;                  /* normal view */
static lv_obj_t *s_qr, *s_ap_name, *s_ap_pass, *s_countdown, *s_prov_state, *s_stop;
static int s_sel = SEL_SETUP;
static bool s_prov_shown;
static char s_qr_ssid[33];                          /* QR rebuilt only when AP name changes */
static uint16_t s_last_secs = UINT16_MAX;
static wifi_prov_state_t s_last_pstate = (wifi_prov_state_t)-1;

static const char *prov_state_text(const wifi_prov_status_t *ps, char *buf, size_t n)
{
    switch (ps->state) {
    case WIFI_PROV_WAITING: return "Waiting for phone...";
    case WIFI_PROV_CLIENT: return "Phone connected";
    case WIFI_PROV_CONNECTING: snprintf(buf, n, "Connecting to \"%s\"", ps->target_ssid); return buf;
    case WIFI_PROV_DONE: return "Done - hotspot closed";
    case WIFI_PROV_FAILED: return "Failed - retry on phone";
    case WIFI_PROV_TIMEOUT: return "Timed out - hotspot closed";
    default: return "Hotspot off";
    }
}

static void sel_paint(void)
{
    if (!s_setup || !s_forget) return;
    lv_obj_t *on = s_sel == SEL_SETUP ? s_setup : s_forget, *off = s_sel == SEL_SETUP ? s_forget : s_setup;
    lv_obj_set_style_outline_width(on, 2, 0);
    lv_obj_set_style_outline_color(on, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_outline_width(off, 0, 0);
}

static void qr_update(const wifi_prov_status_t *ps)
{
    if (!s_qr || !strcmp(s_qr_ssid, ps->ap_ssid)) return;
#if LV_USE_QRCODE
    char txt[96];   /* WIFI:T:WPA;S:<ssid>;P:<pass>;; -- AP names/passwords have no ;,:\ chars */
    int len = snprintf(txt, sizeof(txt), "WIFI:T:WPA;S:%s;P:%s;;", ps->ap_ssid, ps->ap_pass);
    if (len > 0 && len < (int)sizeof(txt)) lv_qrcode_update(s_qr, txt, (uint32_t)len);
    memset(txt, 0, sizeof(txt));
#endif
    snprintf(s_qr_ssid, sizeof(s_qr_ssid), "%s", ps->ap_ssid);
}

static void prov_refresh(wifi_prov_status_t *ps)
{
    char buf[64];
    ui_set_text(s_ap_name, ps->ap_ssid);
    ui_set_text(s_ap_pass, ps->ap_pass);
    qr_update(ps);
    if (ps->seconds_left != s_last_secs) {
        s_last_secs = ps->seconds_left;
        snprintf(buf, sizeof(buf), "%u:%02u left", ps->seconds_left / 60u, ps->seconds_left % 60u);
        ui_set_text(s_countdown, buf);
    }
    ui_set_text(s_prov_state, prov_state_text(ps, buf, sizeof(buf)));
}

static void page_refresh(void)
{
    wifi_status_t st;
    wifi_prov_status_t ps;
    wifi_get_status(&st);
    wifi_prov_get_status(&ps);
    bool prov = prov_active(ps.state);

    if (prov != s_prov_shown) {
        s_prov_shown = prov;
        if (prov) { lv_obj_add_flag(s_normal, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(s_prov, LV_OBJ_FLAG_HIDDEN); }
        else { lv_obj_add_flag(s_prov, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(s_normal, LV_OBJ_FLAG_HIDDEN); }
        s_qr_ssid[0] = '\0';
        s_last_secs = UINT16_MAX;
    }
    if (prov) prov_refresh(&ps);
    else if (s_ap_pass) ui_set_text(s_ap_pass, "");    /* hotspot closed: drop shown password */

    char buf[96];
    if (st.state == WIFI_ST_CONNECTED && st.ip)
        snprintf(buf, sizeof(buf), "%s  %s  %d.%d.%d.%d", state_text(&st), st.ssid,
                 IP2STR(UI_WIFI_IP_U32(st.ip)));
    else if (st.state == WIFI_ST_CONNECTED || st.state == WIFI_ST_CONNECTING)
        snprintf(buf, sizeof(buf), "%s  %s", state_text(&st), st.ssid);
    else snprintf(buf, sizeof(buf), "%s", state_text(&st));
    ui_set_text(s_status, buf);

    /* Why the hotspot just closed (shown once on the normal view). */
    if (ps.state != s_last_pstate) {
        if (ps.state == WIFI_PROV_TIMEOUT) ui_set_text(s_hint, "Hotspot timed out. Tap Set up to retry.");
        else if (ps.state == WIFI_PROV_DONE) ui_set_text(s_hint, "Set up complete.");
        else if (ps.state == WIFI_PROV_OFF && s_last_pstate == WIFI_PROV_FAILED)
            ui_set_text(s_hint, "Hotspot closed after too many failed tries.");
        else if (!prov && st.state == WIFI_ST_FAILED) ui_set_text(s_hint, "Connection failed - tap Set up");
        else if (!prov) ui_set_text(s_hint, "");
        s_last_pstate = ps.state;
    }

    bool on = st.state != WIFI_ST_OFF;
    if (on != lv_obj_has_state(s_switch, LV_STATE_CHECKED)) {
        if (on) lv_obj_add_state(s_switch, LV_STATE_CHECKED);
        else lv_obj_remove_state(s_switch, LV_STATE_CHECKED);
    }
    bool connected = st.state == WIFI_ST_CONNECTED;
    ui_button_set_text(s_setup, connected ? "Set up new network" : "Set up Wi-Fi");
    if (connected) lv_obj_clear_flag(s_forget, LV_OBJ_FLAG_HIDDEN);
    else { lv_obj_add_flag(s_forget, LV_OBJ_FLAG_HIDDEN); s_sel = SEL_SETUP; }
    sel_paint();
    memset(&ps, 0, sizeof(ps));                       /* wipe AP password snapshot */
}

static void page_tick(lv_timer_t *t)
{
    (void)t;
    if (ui_page != PAGE_WIFI || !s_status) return;
    uint32_t seq = wifi_status_seq();
    if (seq == s_seen_seq && !s_prov_shown) return;  /* countdown needs ticks while provisioning */
    s_seen_seq = seq;
    page_refresh();
}

static void do_setup_toggle(void)
{
    wifi_prov_status_t ps;
    wifi_prov_get_status(&ps);
    bool active = prov_active(ps.state);
    memset(&ps, 0, sizeof(ps));
    if (active) { ESP_LOGI(TAG, "Provisioning: stop"); wifi_prov_stop(); }
    else { ESP_LOGI(TAG, "Provisioning: start"); if (wifi_prov_start() != ESP_OK) ESP_LOGW(TAG, "wifi_prov_start failed"); }
    page_refresh();
}

static void do_forget(void)
{
    ESP_LOGI(TAG, "Forget network");
    wifi_forget();
    page_refresh();
}

static void switch_event(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    ESP_LOGI(TAG, "Wi-Fi %s", on ? "on" : "off");
    wifi_set_enabled(on);
}

static void setup_event(lv_event_t *e) { (void)e; s_sel = SEL_SETUP; do_setup_toggle(); }
static void stop_event(lv_event_t *e) { (void)e; do_setup_toggle(); }
static void forget_event(lv_event_t *e) { (void)e; s_sel = SEL_FORGET; do_forget(); }

static void page_delete(lv_event_t *e)
{
    (void)e;
    if (s_timer) lv_timer_delete(s_timer);
    s_timer = NULL;
    s_switch = s_status = s_forget = s_setup = s_hint = NULL;
    s_normal = s_prov = s_qr = s_ap_name = s_ap_pass = s_countdown = s_prov_state = s_stop = NULL;
    s_prov_shown = false;
    s_qr_ssid[0] = '\0';
}

static lv_obj_t *view_box(int top)
{
    lv_obj_t *v = lv_obj_create(ui_root);
    lv_obj_remove_style_all(v);
    lv_obj_set_size(v, ui_screen_w, ui_screen_h - top);
    lv_obj_align(v, LV_ALIGN_TOP_LEFT, 0, top);
    lv_obj_clear_flag(v, LV_OBJ_FLAG_SCROLLABLE);
    return v;
}

void ui_create_wifi(void)
{
    ui_page_header("Wi-Fi");
    const int m = UI_MARGIN, top = UI_HEADER_H + 4;
    const bool portrait = ui_screen_h > ui_screen_w;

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

    const int vtop = top + 36;
    /* Normal view: Set up + Forget. */
    s_normal = view_box(vtop);
    s_setup = ui_button_primary(s_normal, "Set up Wi-Fi", ui_screen_w - 2 * m, 48);
    lv_obj_align(s_setup, LV_ALIGN_TOP_MID, 0, 8);
    lv_obj_add_event_cb(s_setup, setup_event, LV_EVENT_CLICKED, NULL);
    s_hint = ui_label(s_normal, "", 14, UI_TEXT_DIM);
    lv_obj_set_width(s_hint, ui_screen_w - 2 * m);
    lv_label_set_long_mode(s_hint, LV_LABEL_LONG_WRAP);
    lv_obj_align(s_hint, LV_ALIGN_TOP_LEFT, m, 64);
    s_forget = ui_button(s_normal, "Forget", 120, 36);
    lv_obj_align(s_forget, LV_ALIGN_BOTTOM_RIGHT, -m, -8);
    lv_obj_add_event_cb(s_forget, forget_event, LV_EVENT_CLICKED, NULL);

    /* Provisioning view.
     * Landscape (view 320x148): QR left; right column is one flex column
     *   [6 labels][grow spacer][Stop], so Stop can never cover the status line.
     *   6 x montserrat_14 (16 px) + 5 x 1 px pad + spacer + 32 px Stop <= 144.
     * Portrait (view 240x228): QR top-left (smaller), Stop to its right,
     *   bottom-aligned with the QR; labels below both: 4+112+6+101 = 223 <= 228. */
    s_prov = view_box(vtop);
    lv_obj_add_flag(s_prov, LV_OBJ_FLAG_HIDDEN);
    const int qb = 4;                          /* QR white quiet-zone border */
    const int qs = portrait ? 104 : 120;
    const int qt = qs + 2 * qb;                /* outer QR size */
    const int stop_h = 32;
#if LV_USE_QRCODE
    s_qr = lv_qrcode_create(s_prov);
    lv_qrcode_set_size(s_qr, qs);
    lv_qrcode_set_dark_color(s_qr, lv_color_black());
    lv_qrcode_set_light_color(s_qr, lv_color_white());
    lv_obj_set_style_border_color(s_qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(s_qr, qb, 0);
#else   /* simulator lv_conf without LV_USE_QRCODE: same-size placeholder */
    s_qr = lv_obj_create(s_prov);
    lv_obj_remove_style_all(s_qr);
    lv_obj_set_size(s_qr, qt, qt);
    lv_obj_set_style_bg_color(s_qr, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_qr, LV_OPA_COVER, 0);
    lv_obj_t *ql = ui_label(s_qr, "QR", 14, 0x000000);
    lv_obj_center(ql);
#endif
    lv_obj_align(s_qr, LV_ALIGN_TOP_LEFT, m, 4);

    lv_obj_t *col = lv_obj_create(s_prov);
    lv_obj_remove_style_all(col);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_SCROLLABLE);
    int cw = portrait ? ui_screen_w - 2 * m : ui_screen_w - qt - 2 * m - 8;
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 1, 0);
    if (portrait) {
        lv_obj_set_size(col, cw, LV_SIZE_CONTENT);
        lv_obj_align(col, LV_ALIGN_TOP_LEFT, m, 4 + qt + 6);
    } else {
        lv_obj_set_size(col, cw, ui_screen_h - vtop - 4 - 4);
        lv_obj_align(col, LV_ALIGN_TOP_RIGHT, -m, 0);
    }
    ui_label(col, "Hotspot", 12, UI_TEXT_DIM);
    s_ap_name = ui_label(col, "", 20, UI_TEXT);
    ui_label(col, "Password", 12, UI_TEXT_DIM);
    s_ap_pass = ui_label(col, "", 20, UI_TEXT);
    s_countdown = ui_label(col, "", 14, UI_ACCENT);
    s_prov_state = ui_label(col, "", 14, UI_TEXT_DIM);
    lv_obj_set_width(s_prov_state, cw);
    lv_label_set_long_mode(s_prov_state, LV_LABEL_LONG_DOT);

    if (portrait) {
        s_stop = ui_button(s_prov, LV_SYMBOL_STOP " Stop", ui_screen_w - 2 * m - qt - 8, stop_h);
        lv_obj_align(s_stop, LV_ALIGN_TOP_RIGHT, -m, 4 + qt - stop_h);
    } else {
        lv_obj_t *spacer = lv_obj_create(col);
        lv_obj_remove_style_all(spacer);
        lv_obj_set_width(spacer, 1);
        lv_obj_set_flex_grow(spacer, 1);
        lv_obj_t *row = lv_obj_create(col);   /* right-aligns Stop in the column */
        lv_obj_remove_style_all(row);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(row, cw, stop_h);
        s_stop = ui_button(row, LV_SYMBOL_STOP " Stop", 120, stop_h);
        lv_obj_align(s_stop, LV_ALIGN_RIGHT_MID, 0, 0);
    }
    lv_obj_add_event_cb(s_stop, stop_event, LV_EVENT_CLICKED, NULL);

    s_sel = SEL_SETUP;
    s_prov_shown = false;
    s_last_pstate = (wifi_prov_state_t)-1;
    s_seen_seq = UINT32_MAX;
    page_refresh();
    s_timer = lv_timer_create(page_tick, WIFI_POLL_MS, NULL);
}

/* ---- Key hooks for ui_shell (萨尼娅, fdf963f). K0 long = back is in the shell
 *      (hotspot stays on). K1/K2: toggle 配网/忘记 only when connected. ---- */
static bool sel_allowed(void)
{
    if (s_prov_shown || !s_forget) return false;
    return !lv_obj_has_flag(s_forget, LV_OBJ_FLAG_HIDDEN);
}

void ui_wifi_key_next(void) { if (sel_allowed()) { s_sel = !s_sel; sel_paint(); } }
void ui_wifi_key_prev(void) { if (sel_allowed()) { s_sel = !s_sel; sel_paint(); } }

void ui_wifi_key_confirm(void)
{
    if (!s_status) return;
    if (!s_prov_shown && s_sel == SEL_FORGET && sel_allowed()) do_forget();
    else do_setup_toggle();                   /* Set up <-> Stop */
}
