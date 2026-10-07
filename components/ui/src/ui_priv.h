#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "lvgl.h"
#include "media.h"

typedef enum { PAGE_MENU, PAGE_HOME, PAGE_GALLERY, PAGE_AUDIO, PAGE_SETTINGS } ui_page_t;

/* Design tokens for the four button pages (Home/Gallery/Audio/Settings). The
   accent pair keeps the Settings toggle's two personalities: a cyan and a pink
   identity, each with a matching deep stop for gradients. Everything else is
   one shared neutral ramp so the four pages read as one product. */
#define UI_ACCENT (ui_accent_cyan ? 0x6ef0f8 : 0xffb0d0)
#define UI_ACCENT_DEEP (ui_accent_cyan ? 0x2a86d4 : 0xd45f96)
#define UI_BG_TOP 0x070b18
#define UI_BG_BOTTOM 0x121c3c
#define UI_PANEL 0x1e274c /* a touch lighter than the backdrop for glass cards */
#define UI_PANEL_DEEP 0x121933
#define UI_TEXT 0xf7f9ff
#define UI_TEXT_DIM 0xb0badc
#define UI_TEXT_MUTED 0x7380a4
#define UI_INK 0x0b1020 /* primary-button label on the bright accent fill */
#define UI_CARD_RADIUS 20
#define UI_BUTTON_RADIUS 21 /* pill on the 42 px control height */
#define UI_HAIRLINE 0xffffff /* white hairline for glass edges */
#define UI_SHADOW 0x000000
/* Menu-only neutrals: the school photo stays the backdrop; these wash/dock
   colours sit on top of it without competing with the four button pages. */
#define UI_MENU_FALLBACK 0x263b58 /* screen fill before the photo binds */
#define UI_MENU_WASH 0x10203b
#define UI_MENU_DOCK_BG 0x101d35
#define UI_MENU_DOCK_BORDER UI_ACCENT /* follows the Settings accent toggle */

/* The largest title the media task publishes, and therefore the size of the
   UI-owned copy of it: 320 is MEDIA_MAX_W, 48 is TITLE_MAX_H and 16 is
   TITLE_VIEW_H in components/media/src/media.c. Those macros are private to the
   media task, so the numbers are repeated here instead of being exported. */
#define UI_TITLE_BUF_W 320
#define UI_AUDIO_TITLE_BUF_H 48
#define UI_VIEW_TITLE_BUF_H 16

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
extern lv_obj_t *ui_audio_title_label;
extern lv_obj_t *ui_audio_total_label;
extern lv_obj_t *ui_audio_status_label;
extern lv_obj_t *ui_audio_disc;
extern lv_obj_t *ui_audio_progress;
extern lv_obj_t *ui_audio_play_icon;
extern lv_image_dsc_t ui_audio_disc_dsc;
extern lv_image_dsc_t ui_audio_play_icon_dsc;
extern lv_obj_t *ui_gallery_status;
extern lv_obj_t *ui_gallery_mode_button;
extern lv_obj_t *ui_gallery_prev_button;
extern lv_obj_t *ui_gallery_next_button;
extern lv_obj_t *ui_gallery_title_image;
extern lv_image_dsc_t ui_audio_title_dsc;
extern lv_image_dsc_t ui_gallery_title_dsc;
extern lv_image_dsc_t ui_gallery_image_dsc;
/* UI-owned copies of the two titles (see media_audio_title_copy()). NULL when
   PSRAM did not give them out: the titles stay empty then, they are never bound
   to the media task's buffers. */
extern uint16_t *ui_audio_title_buf;
extern uint16_t *ui_view_title_buf;
extern int ui_gallery_shown_frame;
extern int ui_gallery_shown_title;
extern int ui_audio_shown_title;
extern int ui_audio_shown_state;
extern int ui_gallery_button_mode;
extern lv_obj_t *ui_settings_auto_switch;
extern lv_timer_t *ui_home_timer;
extern lv_obj_t *ui_home_labels[4];
extern lv_obj_t *ui_home_titles[4];
extern bool ui_rebuild_requested;

extern const uint8_t _binary_school_320x240_rgb565_start[];
extern const uint8_t _binary_school_320x240_rgb565_end[];
extern const uint8_t _binary_school_240x320_rgb565_start[];
extern const uint8_t _binary_school_240x320_rgb565_end[];

/* The four menu icons are one size and one format: 66x66 RGB565A8 blobs made by
   assets/icons/make_icons.py (66*66*2 bytes of colour, then 66*66 bytes of
   alpha). The blob holds a 56 px app tile plus 5 px of room for its baked drop
   shadow. Swapping the art means rerunning that script and keeping this edge
   length in step with it. */
#define UI_ICON_EDGE 66
#define UI_ICON_BYTES (UI_ICON_EDGE * UI_ICON_EDGE * 3)

extern const uint8_t _binary_icon_home_rgb565a8_start[];
extern const uint8_t _binary_icon_home_rgb565a8_end[];
extern const uint8_t _binary_icon_gallery_rgb565a8_start[];
extern const uint8_t _binary_icon_gallery_rgb565a8_end[];
extern const uint8_t _binary_icon_audio_rgb565a8_start[];
extern const uint8_t _binary_icon_audio_rgb565a8_end[];
extern const uint8_t _binary_icon_settings_rgb565a8_start[];
extern const uint8_t _binary_icon_settings_rgb565a8_end[];

/* The Audio page's vinyl disc and its four transport glyphs, made the same way
   and in the same RGB565A8 blob format by assets/vinyl/make_vinyl.py. The disc is
   one size for both orientations: portrait has to fit a title, a clock, the
   transport row and the volume row under it, and a 150 px disc does not leave
   room for the last of those. */
#define UI_DISC_EDGE 132
#define UI_DISC_BYTES (UI_DISC_EDGE * UI_DISC_EDGE * 3)
#define UI_TRANSPORT_ICON_EDGE 24
#define UI_TRANSPORT_ICON_BYTES (UI_TRANSPORT_ICON_EDGE * UI_TRANSPORT_ICON_EDGE * 3)

extern const uint8_t _binary_disc_132_rgb565a8_start[];
extern const uint8_t _binary_disc_132_rgb565a8_end[];
/* The same disc with a cyan centre label: the label is baked into the bitmap, so
   the Settings accent toggle needs one blob per identity. */
extern const uint8_t _binary_disc_132_cyan_rgb565a8_start[];
extern const uint8_t _binary_disc_132_cyan_rgb565a8_end[];
extern const uint8_t _binary_transport_prev_rgb565a8_start[];
extern const uint8_t _binary_transport_prev_rgb565a8_end[];
extern const uint8_t _binary_transport_play_rgb565a8_start[];
extern const uint8_t _binary_transport_play_rgb565a8_end[];
extern const uint8_t _binary_transport_pause_rgb565a8_start[];
extern const uint8_t _binary_transport_pause_rgb565a8_end[];
extern const uint8_t _binary_transport_next_rgb565a8_start[];
extern const uint8_t _binary_transport_next_rgb565a8_end[];

/* size only picks a font bucket: >= 28 selects Montserrat 32, everything else
   Montserrat 14. No other sizes exist. */
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, uint32_t size, uint32_t color);
lv_obj_t *ui_button(lv_obj_t *parent, const char *text, int width, int height);
/* Same footprint as ui_button, but filled with the accent gradient: the one
   control per page that carries the main action (Play, gallery mode). */
lv_obj_t *ui_button_primary(lv_obj_t *parent, const char *text, int width, int height);
/* A rounded card surface: gradient panel, hairline accent border, soft shadow. */
lv_obj_t *ui_card(lv_obj_t *parent, int width, int height);
/* Round icon button built from a make_vinyl.py / make_icons.py blob. `dsc` is the
   caller's storage and must outlive the button; the icon image is the button's
   only child, so lv_obj_get_child(button, 0) is the glyph to rebind later (the
   play/pause pair swaps it). `primary` fills the disc with the accent gradient
   instead of a hairline ghost ring. */
lv_obj_t *ui_icon_button(lv_obj_t *parent, lv_image_dsc_t *dsc, const uint8_t *blob, int edge, int size,
                         bool primary);
void ui_button_set_text(lv_obj_t *button, const char *text);
/* Sets the text only when it differs from what the label already shows. */
void ui_set_text(lv_obj_t *label, const char *text);
void ui_page_header(const char *title);
/* One-shot entrance motion: fade in while rising `dist` px, after `delay` ms.
   Uses style opacity/translate, so layouts are never disturbed. */
void ui_entrance(lv_obj_t *obj, int dist, int delay);
void ui_bind_rgb565(lv_image_dsc_t *desc, const uint16_t *pixels, int width, int height);
/* Binds a make_icons.py blob: the RGB565 colour plane at stride width*2 followed
   by the alpha plane at stride width, which is the order LVGL reads RGB565A8 in. */
void ui_bind_rgb565a8(lv_image_dsc_t *desc, const uint8_t *blob, int width, int height);

void ui_create_menu(void);
void ui_create_home(void);
void ui_create_gallery(void);
void ui_gallery_apply_scale(void);
void ui_create_audio(void);
void ui_create_settings(void);
void ui_show_page(void);
void ui_refresh_media(lv_timer_t *timer);
