#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "lvgl.h"
#include "media.h"

typedef enum { PAGE_MENU, PAGE_HOME, PAGE_GALLERY, PAGE_AUDIO, PAGE_SETTINGS } ui_page_t;

#define UI_ACCENT (ui_accent_cyan ? 0x72e6e1 : 0xffb7d1)
#define UI_PANEL 0x172842
#define UI_TEXT 0xf4f6ff

extern lv_display_t *ui_display;
extern lv_obj_t *ui_menu_buttons[4];
extern lv_obj_t *ui_menu_icons[4];
extern board_orient_t ui_orientation;
extern int ui_screen_w;
extern int ui_screen_h;
extern ui_page_t ui_page;
extern bool ui_auto_rotate;
extern bool ui_accent_cyan;
extern bool ui_gallery_zoom;
extern bool ui_gallery_info;
extern int ui_audio_volume;
extern lv_obj_t *ui_root;
extern lv_obj_t *ui_gallery_image;
extern lv_obj_t *ui_gallery_info_label;
extern lv_obj_t *ui_gallery_zoom_button;
extern lv_obj_t *ui_audio_volume_label;
extern lv_obj_t *ui_audio_time_label;
extern lv_obj_t *ui_audio_play_button;
extern lv_obj_t *ui_audio_prev_button;
extern lv_obj_t *ui_audio_next_button;
extern lv_obj_t *ui_audio_title_image;
extern lv_obj_t *ui_gallery_status;
extern lv_obj_t *ui_gallery_mode_button;
extern lv_obj_t *ui_gallery_prev_button;
extern lv_obj_t *ui_gallery_next_button;
extern lv_obj_t *ui_gallery_title_image;
extern lv_image_dsc_t ui_audio_title_dsc;
extern lv_image_dsc_t ui_gallery_title_dsc;
extern lv_image_dsc_t ui_gallery_image_dsc;
extern int ui_gallery_shown_frame;
extern int ui_gallery_shown_title;
extern int ui_audio_shown_title;
extern int ui_gallery_button_mode;
extern lv_obj_t *ui_settings_auto_switch;
extern lv_timer_t *ui_home_timer;
extern lv_obj_t *ui_home_labels[4];
extern bool ui_rebuild_requested;

extern const uint8_t _binary_school_320x240_rgb565_start[];
extern const uint8_t _binary_school_320x240_rgb565_end[];
extern const uint8_t _binary_school_240x320_rgb565_start[];
extern const uint8_t _binary_school_240x320_rgb565_end[];

/* size only picks a font bucket: >= 28 selects Montserrat 32, everything else
   Montserrat 14. No other sizes exist. */
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, uint32_t size, uint32_t color);
lv_obj_t *ui_button(lv_obj_t *parent, const char *text, int width, int height);
void ui_button_set_text(lv_obj_t *button, const char *text);
void ui_page_header(const char *title);
void ui_bind_rgb565(lv_image_dsc_t *desc, const uint16_t *pixels, int width, int height);

void ui_create_menu(void);
void ui_create_home(void);
void ui_create_gallery(void);
void ui_gallery_apply_scale(void);
void ui_create_audio(void);
void ui_create_settings(void);
void ui_show_page(void);
void ui_refresh_media(lv_timer_t *timer);
