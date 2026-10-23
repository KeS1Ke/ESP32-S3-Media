#include "ui_priv.h"

lv_display_t *ui_display;
board_orient_t ui_orientation = BOARD_ORIENT_LANDSCAPE;
int ui_screen_w = BOARD_LCD_WIDTH;
int ui_screen_h = BOARD_LCD_HEIGHT;
ui_page_t ui_page = PAGE_MENU;
bool ui_auto_rotate = true;
bool ui_accent_cyan;
bool ui_gallery_zoom;
uint32_t ui_modules = SETTINGS_MODULES_ALL;
uint32_t ui_active_modules;
lv_obj_t *ui_root;
lv_obj_t *ui_gallery_image;
lv_obj_t *ui_audio_volume_label;
lv_obj_t *ui_audio_volume_slider;
lv_obj_t *ui_audio_time_label;
lv_obj_t *ui_audio_title_image;
lv_obj_t *ui_audio_total_label;
lv_obj_t *ui_audio_status_label;
lv_obj_t *ui_audio_progress;
lv_obj_t *ui_gallery_status;
lv_image_dsc_t ui_audio_title_dsc;
lv_image_dsc_t ui_gallery_image_dsc;
uint16_t *ui_audio_title_buf;
uint8_t *ui_audio_title_mask;
int ui_gallery_shown_frame = -1;
int ui_audio_shown_title = -1;
lv_timer_t *ui_home_timer;
lv_timer_t *ui_camera_timer;
lv_obj_t *ui_home_labels[3];
bool ui_rebuild_requested;

void ui_go_back(void)
{
    if (ui_page == PAGE_MENU) return;
    if (ui_page == PAGE_WIFI && ui_wifi_back()) return;
    switch (ui_page) {
    case PAGE_WEATHER:
    case PAGE_WIFI: ui_page = PAGE_HOME; break;
    case PAGE_USAGE: ui_page = PAGE_PLANS; break;
    default: ui_page = PAGE_MENU; break;
    }
    ui_rebuild_requested = true;
}

void ui_create_for_page(ui_page_t page)
{
    switch (page) {
    case PAGE_WEATHER: ui_create_weather(); break;
    case PAGE_HOME: ui_create_home(); break;
    case PAGE_MODULES: ui_create_modules(); break;
    case PAGE_GALLERY: ui_create_gallery(); break;
    case PAGE_AUDIO: ui_create_audio(); break;
    case PAGE_CAMERA: ui_create_camera(); break;
    case PAGE_VIDEO: ui_create_video(); break;
    case PAGE_WIFI: ui_create_wifi(); break;
    case PAGE_PLANS: ui_create_plans(); break;
    case PAGE_USAGE: ui_create_usage(); break;
    case PAGE_SETTINGS: ui_create_home(); break;
    case PAGE_MENU:
    default: break;
    }
}

lv_obj_t *ui_settings_auto_switch;
lv_obj_t *ui_home_titles[3];
