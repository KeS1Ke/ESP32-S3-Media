#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "lvgl.h"
#include "media.h"
#include "settings_store.h"
#include "wifi.h"

typedef enum {
    PAGE_MENU,
    PAGE_HOME,
    PAGE_GALLERY,
    PAGE_AUDIO,
    PAGE_SETTINGS,
    PAGE_CAMERA = 5,
    PAGE_WIFI = 6,
    PAGE_PLANS = 7,
    PAGE_USAGE = 8,
    PAGE_VIDEO = 9,
    PAGE_MODULES = 10,
    PAGE_WEATHER = 11
} ui_page_t;

void ui_create_weather(void);
void ui_go_back(void);
bool ui_wifi_back(void);

/* Design tokens — ink paper + one warm accent (editorial, not glass / not navy flat).
   Near-white panels, charcoal type, terracotta accent (or cool teal via Settings). */
#define UI_ACCENT (ui_accent_cyan ? 0x1F7A8C : 0xC45C26)
#define UI_BG_TOP 0xF2EDE4
#define UI_BG_BOTTOM 0xE8E2D6
#define UI_PANEL 0xFFFCF7
#define UI_PANEL_DEEP 0xE4DDD0
#define UI_TEXT 0x1C1915
#define UI_TEXT_DIM 0x4A453C
#define UI_TEXT_MUTED 0x8A8478
#define UI_INK 0xFFFCF7
#define UI_CARD_RADIUS 4
#define UI_BUTTON_RADIUS 4
#define UI_HAIRLINE 0xD4CBB8
#define UI_MARGIN 16
#define UI_HEADER_H 52
/* Menu-only neutrals for the school-photo icon dock (glass-era restore). */
#define UI_MENU_FALLBACK 0x263b58
#define UI_MENU_DOCK_BG 0x101d35
#define UI_MENU_DOCK_BORDER UI_ACCENT

/* The largest title the media task publishes, and therefore the size of the
   UI-owned copy of it: 320 is MEDIA_MAX_W, 16 is the one cell height the Audio
   line draws at (TITLE_MAX_H in components/media/src/media.c, TEXT_TITLE_LINE_H
   in media_internal.h). Those macros are private to the media task, so the
   numbers are repeated here instead of being exported. */
#define UI_TITLE_BUF_W 320
#define UI_AUDIO_TITLE_BUF_H 16
/* The media refresh timer: 200 ms is enough for the status/progress lines, but
   the Audio marquee republishes a frame about every 42 ms (24 px/s), so the
   Audio page polls at that rhythm and every other page keeps the slow one. */
#define UI_MEDIA_REFRESH_MS 200
#define UI_AUDIO_REFRESH_MS 40
/* The media task decodes a video frame as fast as it can, so a rebind is worth
   painting the moment it happens rather than up to a refresh period later; the Video
   page polls this fast and asks for the repaint (ui_video_paint_requested()). */
#define UI_VIDEO_REFRESH_MS 5
void ui_video_show_controls(bool selecting);

extern lv_display_t *ui_display;
extern board_orient_t ui_orientation;
extern int ui_screen_w;
extern int ui_screen_h;
extern ui_page_t ui_page;
extern bool ui_auto_rotate;
extern bool ui_accent_cyan;
extern bool ui_gallery_zoom;
/* Saved module mask (settings_module_t bits). Disabled blocks are hidden from
 * the menu and skipped by the boot chain after the next restart. */
extern uint32_t ui_modules;
/* Immutable boot mask; edits to ui_modules take effect only after restart. */
extern uint32_t ui_active_modules;
extern lv_obj_t *ui_root;
extern lv_obj_t *ui_gallery_image;
extern lv_obj_t *ui_audio_volume_label;
extern lv_obj_t *ui_audio_volume_slider;
extern lv_obj_t *ui_audio_time_label;
extern lv_obj_t *ui_audio_title_image;
extern lv_obj_t *ui_audio_total_label;
extern lv_obj_t *ui_audio_status_label;
extern lv_obj_t *ui_audio_progress;
extern lv_obj_t *ui_gallery_status;
extern lv_image_dsc_t ui_audio_title_dsc;
extern lv_image_dsc_t ui_gallery_image_dsc;
/* UI-owned Audio title copy (see media_audio_title_copy()). NULL when PSRAM did
   not give it out. One 16 px line wide. */
extern uint16_t *ui_audio_title_buf;
/* A8 mask of the Audio title, same pixel count as ui_audio_title_buf. */
extern uint8_t *ui_audio_title_mask;
extern int ui_gallery_shown_frame;
extern int ui_audio_shown_title;
extern lv_timer_t *ui_home_timer;
extern lv_timer_t *ui_camera_timer;
extern lv_obj_t *ui_home_labels[3];
extern lv_obj_t *ui_home_titles[3];
extern lv_obj_t *ui_settings_auto_switch;
extern void ui_button_set_text(lv_obj_t *button, const char *text);
extern bool ui_rebuild_requested;

extern const uint8_t _binary_menu_bg_320x240_rgb565_start[];
extern const uint8_t _binary_menu_bg_320x240_rgb565_end[];
extern const uint8_t _binary_menu_bg_240x320_rgb565_start[];
extern const uint8_t _binary_menu_bg_240x320_rgb565_end[];

extern const uint8_t _binary_school_320x240_rgb565_start[];
extern const uint8_t _binary_school_320x240_rgb565_end[];
extern const uint8_t _binary_school_240x320_rgb565_start[];
extern const uint8_t _binary_school_240x320_rgb565_end[];

/* The seven menu icons are one size and one format: 66x66 RGB565A8 blobs made by
   assets/icons/make_icons.py (66*66*2 bytes of colour, then 66*66 bytes of
   alpha). The blob holds a 56 px app tile plus 5 px of room for its baked drop
   shadow. Swapping the art means rerunning that script and keeping this edge
   length in step with it. */
#define UI_ICON_EDGE 66
#define UI_ICON_BYTES (UI_ICON_EDGE * UI_ICON_EDGE * 3)

extern const uint8_t _binary_icon_settings_rgb565a8_start[];
extern const uint8_t _binary_icon_settings_rgb565a8_end[];
extern const uint8_t _binary_icon_gallery_rgb565a8_start[];
extern const uint8_t _binary_icon_gallery_rgb565a8_end[];
extern const uint8_t _binary_icon_video_rgb565a8_start[];
extern const uint8_t _binary_icon_video_rgb565a8_end[];
extern const uint8_t _binary_icon_audio_rgb565a8_start[];
extern const uint8_t _binary_icon_audio_rgb565a8_end[];
extern const uint8_t _binary_icon_camera_rgb565a8_start[];
extern const uint8_t _binary_icon_camera_rgb565a8_end[];
extern const uint8_t _binary_icon_modules_rgb565a8_start[];
extern const uint8_t _binary_icon_modules_rgb565a8_end[];

/* size only picks a font bucket: >= 28 selects Montserrat 32, everything else
   Montserrat 14. No other sizes exist. */
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, uint32_t size, uint32_t color);
lv_obj_t *ui_button(lv_obj_t *parent, const char *text, int width, int height);
/* Solid accent fill for the main action. */
lv_obj_t *ui_button_primary(lv_obj_t *parent, const char *text, int width, int height);
/* Flat paper panel: soft fill, sharp editorial radius, thin hairline. */
lv_obj_t *ui_card(lv_obj_t *parent, int width, int height);
/* Sets the text only when it differs from what the label already shows. */
void ui_set_text(lv_obj_t *label, const char *text);
void ui_page_header(const char *title);
/* Thin horizontal rule used as editorial divider. */
lv_obj_t *ui_hairline(lv_obj_t *parent, int width);
/* One-shot entrance motion: fade in after `delay` ms. */
void ui_entrance(lv_obj_t *obj, int delay);
void ui_bind_rgb565(lv_image_dsc_t *desc, const uint16_t *pixels, int width, int height);
/* Binds a make_icons.py blob: the RGB565 colour plane at stride width*2 followed
   by the alpha plane at stride width, which is the order LVGL reads RGB565A8 in. */
void ui_bind_rgb565a8(lv_image_dsc_t *desc, const uint8_t *blob, int width, int height);
/* Editorial switch: paper-deep track, accent indicator, white knob, no shadow. */
void ui_switch_style(lv_obj_t *sw);

void ui_keys_tick(void);
void ui_create_menu(void);
void ui_create_home(void);
void ui_create_modules(void);
void ui_create_gallery(void);
void ui_gallery_apply_scale(void);
void ui_gallery_show_placeholder(void);
/* While a delete confirm or a rejected delete is on screen, the status line
   belongs to that message. *text is a stable literal. */
bool ui_gallery_status_override(const char **text);
void ui_create_audio(void);
void ui_create_camera(void);
void ui_create_video(void);
/* True once per frame the Video page has just rebound, and clears it. The shell
   paints the display right after lv_timer_handler() so a fresh frame does not wait
   out LV_DEF_REFR_PERIOD (33 ms) on top of the poll period. */
bool ui_video_paint_requested(void);
/* Create dispatch for inner pages (incl. PAGE_CAMERA). ui_shell should call this
   from ui_show_page() instead of an in-file switch — Sanya owns open/close keys. */
void ui_create_for_page(ui_page_t page);
/* Capture feedback hook for Sanya's K0 short: bump shot counter + 150 ms flash. */
void ui_camera_on_captured(void);
void ui_camera_toggle_review(void);
void ui_camera_cycle_fit(void);
void ui_camera_toggle_mirror(void);
void ui_camera_toggle_flip(void);
void ui_camera_toggle_rotate(void);
void ui_show_page(void);
void ui_refresh_media(lv_timer_t *timer);

void ui_create_wifi(void);
lv_obj_t *ui_wifi_status_icon_create(lv_obj_t *parent);
void ui_wifi_key_next(void);
void ui_wifi_key_prev(void);
void ui_wifi_key_confirm(void);

void ui_create_plans(void);
void ui_create_usage(void);
extern const uint8_t _binary_icon_plans_rgb565a8_start[];
extern const uint8_t _binary_icon_plans_rgb565a8_end[];

void ui_camera_release_resources(void);

void ui_remote_tick(void);
void ui_reminder_tick(void);
unsigned ui_camera_remote_flags(void);
