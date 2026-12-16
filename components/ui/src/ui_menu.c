#include "ui_priv.h"

#include "esp_log.h"

static const char *TAG = "s3media_menu";

/* Desktop order, followed by the always-present Modules tile. A block whose
   settings bit is clear is hidden here; the boot chain reads the same mask, so
   an icon never opens a service that was skipped. */
typedef struct {
    uint32_t module;
    ui_page_t page;
    const uint8_t *blob;
} menu_entry_t;

static const menu_entry_t menu_entries[] = {
    {SETTINGS_MODULE_SETTING, PAGE_HOME, _binary_icon_settings_rgb565a8_start},
    {SETTINGS_MODULE_GALLERY, PAGE_GALLERY, _binary_icon_gallery_rgb565a8_start},
    {SETTINGS_MODULE_VIDEO, PAGE_VIDEO, _binary_icon_video_rgb565a8_start},
    {SETTINGS_MODULE_AUDIO, PAGE_AUDIO, _binary_icon_audio_rgb565a8_start},
    {SETTINGS_MODULE_CAMERA, PAGE_CAMERA, _binary_icon_camera_rgb565a8_start},
};
#define MENU_ENTRY_COUNT (int)(sizeof(menu_entries) / sizeof(menu_entries[0]))
/* One tile per block plus the Modules tile. */
#define MENU_MAX (MENU_ENTRY_COUNT + 1)

/* One image per button. The art is a Material 3 app tile -- gradient, squircle,
   white Material-like glyph and a baked drop shadow -- composited by
   assets/icons/make_icons.py into 66x66 RGB565A8 blobs and embedded through
   EMBED_FILES. The picture *is* the button: ui_create_menu() keeps the button
   itself transparent. The descriptors are static because lv_image_set_src()
   keeps the pointer. */
static ui_page_t menu_pages[MENU_MAX];
static lv_image_dsc_t menu_icon_dsc[MENU_MAX];

/* Icon tiles stay transparent; press dims slightly (no transform -- host LVGL). */
static const lv_style_prop_t menu_press_props[] = {LV_STYLE_OPA, LV_STYLE_PROP_INV};
static lv_style_transition_dsc_t menu_press_transition = {menu_press_props, NULL, lv_anim_path_ease_out, 120, 0};

static void menu_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    const int index = (int)(intptr_t)lv_event_get_user_data(event);
    if (index < 0 || index >= MENU_MAX) return;
    ui_page = menu_pages[index];
    ESP_LOGI(TAG, "Open page %d", (int)ui_page);
    ui_rebuild_requested = true;
}

/* Landscape: one row up to four tiles, otherwise two rows (3+3 for six).
   Portrait: two columns, one to three rows centered below the 26 px top
   At-a-Glance pill bar (horizontal pitch 74 px, vertical pitch 68 px). */
static void menu_place(lv_obj_t *button, int index, int count, bool portrait)
{
    if (portrait) {
        const int rows = (count + 1) / 2;
        const int row = index / 2;
        const int first = row * 2;
        const int in_row = count - first < 2 ? count - first : 2;
        const int col = index - first;
        const int x = ((2 * col) - (in_row - 1)) * 37;
        const int y = row * 68 - (rows - 1) * 34 + 14;
        lv_obj_align(button, LV_ALIGN_CENTER, x, y);
        return;
    }
    if (count <= 4) {
        const int x = ((2 * index) - (count - 1)) * 37;
        lv_obj_align(button, LV_ALIGN_BOTTOM_MID, x, -87);
        return;
    }
    const int top = (count + 1) / 2;
    const bool in_top = index < top;
    const int idx = in_top ? index : index - top;
    const int in_row = in_top ? top : count - top;
    const int x = ((2 * idx) - (in_row - 1)) * 37;
    lv_obj_align(button, LV_ALIGN_BOTTOM_MID, x, in_top ? -82 : -12);
}

static void create_top_pill(lv_obj_t *screen)
{
    lv_obj_t *pill = lv_obj_create(screen);
    lv_obj_remove_style_all(pill);
    lv_obj_set_size(pill, ui_screen_w - 24, 26);
    lv_obj_align(pill, LV_ALIGN_TOP_MID, 0, 6);
    lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(UI_SCRIM_BG), 0);
    lv_obj_set_style_bg_opa(pill, (lv_opa_t)191, 0);
    lv_obj_set_style_border_width(pill, 1, 0);
    lv_obj_set_style_border_color(pill, lv_color_hex(UI_SCRIM_BORDER), 0);
    lv_obj_set_style_border_opa(pill, LV_OPA_COVER, 0);
    lv_obj_clear_flag(pill, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    ui_google_dots(pill, 5, 7, LV_ALIGN_LEFT_MID, 10, 0);

    lv_obj_t *brand = ui_label(pill, "S3 Media", 12, 0xFFFFFF);
    lv_obj_align(brand, LV_ALIGN_LEFT_MID, 42, 0);

    /* ui_wifi_status_icon_create paints light-surface colors (UI_ACCENT/UI_TEXT/muted grey),
       so mount it on a compact white status chip for crisp contrast inside the dark pill. */
    lv_obj_t *wifi_chip = lv_obj_create(pill);
    lv_obj_remove_style_all(wifi_chip);
    lv_obj_set_size(wifi_chip, 28, 18);
    lv_obj_align(wifi_chip, LV_ALIGN_RIGHT_MID, -6, 0);
    lv_obj_set_style_radius(wifi_chip, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(wifi_chip, lv_color_hex(UI_PANEL), 0);
    lv_obj_set_style_bg_opa(wifi_chip, LV_OPA_90, 0);
    lv_obj_clear_flag(wifi_chip, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *wifi_icon = ui_wifi_status_icon_create(wifi_chip);
    lv_obj_center(wifi_icon);
}

void ui_create_menu(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen, lv_color_hex(UI_MENU_FALLBACK), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_dir(screen, LV_GRAD_DIR_NONE, 0);

    static lv_image_dsc_t background;
    /* User-supplied wallpaper (assets/menu-bg-*.rgb565); no dark wash -- art is
       already dark space and a wash muddies the accretion-disk glow. Icon tiles
       stay readable on their own opaque squircle art. */
    ui_bind_rgb565(&background,
                   (const uint16_t *)(ui_screen_w == BOARD_LCD_WIDTH ? _binary_menu_bg_320x240_rgb565_start
                                                                     : _binary_menu_bg_240x320_rgb565_start),
                   ui_screen_w, ui_screen_h);
    lv_obj_t *image = lv_image_create(screen);
    lv_image_set_src(image, &background);
    lv_obj_set_size(image, ui_screen_w, ui_screen_h);
    lv_obj_align(image, LV_ALIGN_CENTER, 0, 0);
    lv_obj_move_background(image);

    create_top_pill(screen);

    /* Collect the visible tiles: enabled blocks in desktop order, Modules last. */
    const uint8_t *blobs[MENU_MAX];
    int count = 0;
    for (int i = 0; i < MENU_ENTRY_COUNT; ++i) {
        if (!SETTINGS_MODULE_ON(ui_active_modules, menu_entries[i].module)) continue;
        menu_pages[count] = menu_entries[i].page;
        blobs[count] = menu_entries[i].blob;
        ++count;
    }
    menu_pages[count] = PAGE_MODULES;
    blobs[count] = _binary_icon_modules_rgb565a8_start;
    ++count;

    const bool portrait = ui_screen_h > ui_screen_w;
    for (int i = 0; i < count; ++i) {
        lv_obj_t *button = lv_button_create(screen);
        lv_obj_set_size(button, portrait ? 74 : 66, 66);
        menu_place(button, i, count, portrait);
        /* The button is the touch target only: background, border and shadow all
           stay off so the tile picture is the entire visual. */
        lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(button, 0, 0);
        lv_obj_set_style_shadow_width(button, 0, 0);
        lv_obj_set_style_pad_all(button, 0, 0);
        lv_obj_set_style_outline_width(button, 0, 0);
        lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_opa(button, LV_OPA_70, LV_STATE_PRESSED);
        lv_obj_set_style_transition(button, &menu_press_transition, LV_STATE_PRESSED);
        lv_obj_set_style_transition(button, &menu_press_transition, LV_STATE_DEFAULT);
        lv_obj_add_event_cb(button, menu_event, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        /* lv_image is not clickable by default, so taps still reach the button. */
        ui_bind_rgb565a8(&menu_icon_dsc[i], blobs[i], UI_ICON_EDGE, UI_ICON_EDGE);
        lv_obj_t *icon = lv_image_create(button);
        lv_image_set_src(icon, &menu_icon_dsc[i]);
        lv_obj_center(icon);
        ui_entrance(button, 40 + i * 45);
    }
}
