#include "ui_priv.h"

#include "esp_log.h"

static const char *TAG = "box3_menu";

static const ui_page_t menu_pages[4] = {PAGE_HOME, PAGE_GALLERY, PAGE_AUDIO, PAGE_SETTINGS};
_Static_assert(sizeof(menu_pages) / sizeof(menu_pages[0]) == sizeof(ui_menu_buttons) / sizeof(ui_menu_buttons[0]),
               "menu_pages must match the button count");

static const char *const menu_labels[4] = {"Home", "Gallery", "Audio", "Settings"};
static const char *const menu_index[4] = {"01", "02", "03", "04"};

static const lv_style_prop_t menu_press_props[] = {LV_STYLE_BG_OPA, LV_STYLE_PROP_INV};
static lv_style_transition_dsc_t menu_press_transition = {menu_press_props, NULL, lv_anim_path_ease_out, 100, 0};

static void menu_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    const int index = (int)(intptr_t)lv_event_get_user_data(event);
    ui_menu_focus = index;
    ui_page = menu_pages[index];
    ESP_LOGI(TAG, "Open page %d", index + 1);
    ui_rebuild_requested = true;
}

void ui_menu_focus_apply(void)
{
    if (ui_page != PAGE_MENU) return;
    if (ui_menu_focus < 0) ui_menu_focus = 0;
    if (ui_menu_focus > 3) ui_menu_focus = 3;
    for (int i = 0; i < 4; ++i) {
        lv_obj_t *btn = ui_menu_buttons[i];
        if (!btn) continue;
        const bool focused = (i == ui_menu_focus);
        lv_obj_set_style_bg_color(btn, lv_color_hex(focused ? UI_MENU_TILE_FOCUS : UI_MENU_TILE), 0);
        /* Child 0 = left accent bar; 1 = index; 2 = title. */
        lv_obj_t *bar = lv_obj_get_child(btn, 0);
        if (bar) lv_obj_set_style_bg_opa(bar, focused ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_t *idx = lv_obj_get_child(btn, 1);
        if (idx) lv_obj_set_style_text_color(idx, lv_color_hex(focused ? UI_ACCENT : UI_TEXT_MUTED), 0);
        lv_obj_t *title = lv_obj_get_child(btn, 2);
        if (title) lv_obj_set_style_text_color(title, lv_color_hex(focused ? UI_TEXT : UI_TEXT_DIM), 0);
    }
}

void ui_create_menu(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen, lv_color_hex(UI_MENU_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_dir(screen, LV_GRAD_DIR_NONE, 0);

    /* Masthead — magazine issue head, not icon dock. */
    lv_obj_t *brand = ui_label(screen, "BOX3", 30, UI_TEXT);
    lv_obj_align(brand, LV_ALIGN_TOP_LEFT, UI_MARGIN, 6);
    lv_obj_t *issue = ui_label(screen, "Pages", 14, UI_TEXT_MUTED);
    lv_obj_align(issue, LV_ALIGN_TOP_RIGHT, -UI_MARGIN, 16);

    lv_obj_t *rule = ui_hairline(screen, ui_screen_w - 2 * UI_MARGIN);
    lv_obj_align(rule, LV_ALIGN_TOP_LEFT, UI_MARGIN, 44);
    lv_obj_t *tick = lv_obj_create(screen);
    lv_obj_remove_style_all(tick);
    lv_obj_set_size(tick, 40, 2);
    lv_obj_align(tick, LV_ALIGN_TOP_LEFT, UI_MARGIN, 43);
    lv_obj_set_style_bg_color(tick, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_bg_opa(tick, LV_OPA_COVER, 0);
    lv_obj_clear_flag(tick, LV_OBJ_FLAG_CLICKABLE);

    const bool portrait = ui_screen_h > ui_screen_w;
    const int row_w = ui_screen_w - 2 * UI_MARGIN;
    const int gap = portrait ? 8 : 4;
    const int origin_y = 52;
    const int avail = ui_screen_h - origin_y - UI_MARGIN;
    int row_h = (avail - 3 * gap) / 4;
    if (row_h > 56) row_h = 56;
    if (row_h < 36) row_h = 36;

    for (int i = 0; i < 4; ++i) {
        lv_obj_t *button = lv_button_create(screen);
        ui_menu_buttons[i] = button;
        ui_menu_icons[i] = NULL;
        lv_obj_set_size(button, row_w, row_h);
        lv_obj_set_pos(button, UI_MARGIN, origin_y + i * (row_h + gap));
        lv_obj_set_style_radius(button, UI_CARD_RADIUS, 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(UI_MENU_TILE), 0);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(button, 1, 0);
        lv_obj_set_style_border_color(button, lv_color_hex(UI_HAIRLINE), 0);
        lv_obj_set_style_border_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_shadow_width(button, 0, 0);
        lv_obj_set_style_outline_width(button, 0, 0);
        lv_obj_set_style_pad_all(button, 0, 0);
        lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_opa(button, LV_OPA_70, LV_STATE_PRESSED);
        lv_obj_set_style_transition(button, &menu_press_transition, LV_STATE_PRESSED);
        lv_obj_set_style_transition(button, &menu_press_transition, LV_STATE_DEFAULT);
        lv_obj_add_event_cb(button, menu_event, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *bar = lv_obj_create(button);
        lv_obj_remove_style_all(bar);
        lv_obj_set_size(bar, 3, row_h - 10);
        lv_obj_align(bar, LV_ALIGN_LEFT_MID, 3, 0);
        lv_obj_set_style_radius(bar, 1, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(UI_ACCENT), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE);

        /* Large index + name — editorial list, not 2×2 tiles. */
        lv_obj_t *idx = ui_label(button, menu_index[i], 30, UI_TEXT_MUTED);
        lv_obj_align(idx, LV_ALIGN_LEFT_MID, 14, 0);

        lv_obj_t *title = ui_label(button, menu_labels[i], 14, UI_TEXT_DIM);
        lv_obj_align(title, LV_ALIGN_LEFT_MID, 70, 0);

        lv_obj_t *chev = ui_label(button, LV_SYMBOL_RIGHT, 14, UI_TEXT_MUTED);
        lv_obj_align(chev, LV_ALIGN_RIGHT_MID, -12, 0);

        ui_entrance(button, 0, 30 + i * 35);
    }
    ui_entrance(brand, 0, 0);
    ui_entrance(issue, 0, 10);
    ui_entrance(rule, 0, 20);
    ui_menu_focus_apply();
}
