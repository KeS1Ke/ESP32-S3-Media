#include "ui_priv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "camera.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

/* grab/release/info are provided by components/camera. A host backend existed
   in the removed simulator. The GNU weak fallbacks that used to
   live here shadowed those implementations at archive-link time, so they are gone. */

static const char *TAG = "box3_camera";

#define UI_CAMERA_REFRESH_MS 33
#define UI_CAMERA_FLASH_MS 150

static lv_obj_t *s_preview;
static lv_obj_t *s_overlay;
static lv_obj_t *s_shot_label;
static lv_obj_t *s_review_img;
static lv_obj_t *s_review_hint;
static lv_obj_t *s_flash;
static lv_image_dsc_t s_preview_dsc;
static lv_image_dsc_t s_review_dsc;
static camera_frame_t s_held;
static bool s_have_held;
static uint32_t s_last_seq;
static uint32_t s_capture_seq;
static uint16_t *s_frame_copy;
static int s_shot_count;
static int64_t s_flash_until_us;
static bool s_fill_mode; /* false = letterbox/fit, true = crop/fill */
static bool s_review_on;
static uint16_t *s_review_buf;
static int s_review_w;
static int s_review_h;
/* Orientation (UI-side pixel remap; GC0308 mount direction is unknown until
   tested on hardware, so these are user toggles, HAL untouched). */
static bool s_mirror;  /* horizontal */
static bool s_flip;    /* vertical */
static bool s_rotate;  /* 90 deg clockwise, for portrait */
static uint16_t *s_xform_buf;
static size_t s_xform_cap; /* pixels */
static lv_obj_t *s_btn_mirror;
static lv_obj_t *s_btn_flip;
static lv_obj_t *s_btn_rotate;

static void apply_preview_scale(void)
{
    if (!s_preview || s_preview_dsc.header.w == 0 || s_preview_dsc.header.h == 0) return;
    const int area_w = ui_screen_w;
    const int area_h = ui_screen_h - UI_HEADER_H;
    if (area_w < 1 || area_h < 1) return;
    const uint32_t sx = (uint32_t)area_w * 256U / s_preview_dsc.header.w;
    const uint32_t sy = (uint32_t)area_h * 256U / s_preview_dsc.header.h;
    const uint32_t scale = s_fill_mode ? (sx > sy ? sx : sy) : (sx < sy ? sx : sy);
    const uint32_t use = scale ? scale : 256;
    lv_image_set_scale(s_preview, use);
    const int drawn_h = (int)(s_preview_dsc.header.h * use / 256);
    lv_obj_align(s_preview, LV_ALIGN_TOP_MID, 0, UI_HEADER_H + (area_h - drawn_h) / 2);
}

static void apply_review_scale(void)
{
    if (!s_review_img || s_review_dsc.header.w == 0 || s_review_dsc.header.h == 0) return;
    const int area_w = ui_screen_w;
    const int area_h = ui_screen_h - UI_HEADER_H;
    if (area_w < 1 || area_h < 1) return;
    const uint32_t sx = (uint32_t)area_w * 256U / s_review_dsc.header.w;
    const uint32_t sy = (uint32_t)area_h * 256U / s_review_dsc.header.h;
    const uint32_t scale = sx < sy ? sx : sy;
    const uint32_t use = scale ? scale : 256;
    lv_image_set_scale(s_review_img, use);
    const int drawn_h = (int)(s_review_dsc.header.h * use / 256);
    lv_obj_align(s_review_img, LV_ALIGN_TOP_MID, 0, UI_HEADER_H + (area_h - drawn_h) / 2);
}

static void refresh_overlay(camera_state_t state)
{
    if (!s_overlay) return;
    if (state == CAMERA_STATE_STREAMING || s_review_on) {
        lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
    if (state == CAMERA_STATE_OPENING) {
        ui_set_text(s_overlay, "Opening camera...");
    } else if (state == CAMERA_STATE_ERROR) {
        ui_set_text(s_overlay, "Camera error");
    } else {
        ui_set_text(s_overlay, "Camera not ready — check GC0308 (J8)");
    }
}

static void refresh_shot_label(void)
{
    if (!s_shot_label) return;
    char text[64];
    snprintf(text, sizeof(text), "Shots %d  %s%s%s%s", s_shot_count, s_fill_mode ? "fill" : "fit",
             s_mirror ? "  M" : "", s_flip ? "  F" : "", s_rotate ? "  R90" : "");
    ui_set_text(s_shot_label, text);
}

static bool snapshot_review_from_held(void)
{
    if (!s_have_held || !s_held.pixels || s_held.width < 1 || s_held.height < 1) return false;
    const size_t bytes = (size_t)s_held.width * (size_t)s_held.height * sizeof(uint16_t);
    uint16_t *buf = s_review_buf;
    if (!buf || s_review_w != s_held.width || s_review_h != s_held.height) {
        free(s_review_buf);
        s_review_buf = NULL;
        buf = (uint16_t *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!buf) buf = (uint16_t *)malloc(bytes);
        if (!buf) return false;
        s_review_buf = buf;
        s_review_w = s_held.width;
        s_review_h = s_held.height;
    }
    memcpy(s_review_buf, s_held.pixels, bytes);
    ui_bind_rgb565(&s_review_dsc, s_review_buf, s_review_w, s_review_h);
    if (s_review_img) {
        lv_image_set_src(s_review_img, &s_review_dsc);
        lv_obj_set_size(s_review_img, s_review_w, s_review_h);
        apply_review_scale();
    }
    return true;
}

/* Remap src into the UI-owned buffer. Returns NULL when no transform is on
   (caller binds the camera frame directly) or on allocation failure. */
static const uint16_t *transform_frame(const camera_frame_t *f, int *out_w, int *out_h)
{
    *out_w = f->width;
    *out_h = f->height;
    const size_t n = (size_t)f->width * (size_t)f->height;
    if (!s_xform_buf || s_xform_cap < n) {
        free(s_xform_buf);
        s_xform_buf = (uint16_t *)heap_caps_malloc(n * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_xform_buf) s_xform_buf = (uint16_t *)malloc(n * sizeof(uint16_t));
        s_xform_cap = s_xform_buf ? n : 0;
        if (!s_xform_buf) return NULL;
    }
    const int w = f->width, h = f->height;
    const uint16_t *src = (const uint16_t *)f->pixels;
    uint16_t *dst = s_xform_buf;
    if (!s_rotate) {
        for (int y = 0; y < h; ++y) {
            const int sy = s_flip ? (h - 1 - y) : y;
            const uint16_t *row = src + (size_t)sy * w;
            uint16_t *drow = dst + (size_t)y * w;
            if (s_mirror) {
                for (int x = 0; x < w; ++x) drow[x] = row[w - 1 - x];
            } else {
                memcpy(drow, row, (size_t)w * sizeof(uint16_t));
            }
        }
    } else {
        /* Mirror/flip apply in source space, then rotate 90 deg CW:
           dst(dx,dy) with dst size h x w, dx in [0,h), dy in [0,w):
           sx = dy, sy = h-1-dx. */
        for (int dy = 0; dy < w; ++dy) {
            uint16_t *drow = dst + (size_t)dy * h;
            int sx = dy;
            if (s_mirror) sx = w - 1 - sx;
            for (int dx = 0; dx < h; ++dx) {
                int sy = h - 1 - dx;
                if (s_flip) sy = h - 1 - sy;
                drow[dx] = src[(size_t)sy * w + sx];
            }
        }
        *out_w = h;
        *out_h = w;
    }
    return dst;
}

static void bind_preview(const camera_frame_t *frame)
{
    int w, h;
    const uint16_t *px = transform_frame(frame, &w, &h);
    if (!px) {
        px = (const uint16_t *)frame->pixels;
        w = frame->width;
        h = frame->height;
    }
    ui_bind_rgb565(&s_preview_dsc, px, w, h);
    if (s_preview) {
        lv_image_set_src(s_preview, &s_preview_dsc);
        lv_obj_set_size(s_preview, w, h);
        apply_preview_scale();
    }
}

static void camera_tick(lv_timer_t *timer)
{
    (void)timer;
    if (ui_page != PAGE_CAMERA) return;

    media_camera_info_t capture;
    media_camera_info(&capture);
    if (capture.seq != s_capture_seq) {
        s_capture_seq = capture.seq;
        if (capture.error == ESP_OK) {
            ui_camera_on_captured();
            s_shot_count = capture.count;
            refresh_shot_label();
        } else {
            ESP_LOGW(TAG, "Capture failed: %s", esp_err_to_name(capture.error));
        }
    }
    const int64_t now = esp_timer_get_time();
    if (s_flash && s_flash_until_us > 0) {
        if (now >= s_flash_until_us) {
            lv_obj_add_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
            s_flash_until_us = 0;
        } else {
            lv_obj_remove_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
        }
    }

    const camera_state_t state = camera_state();
    refresh_overlay(state);

    if (s_review_on) {
        /* Review shows the frozen last-shot thumbnail; skip live grab. */
        return;
    }

    if (state != CAMERA_STATE_STREAMING) {
        s_have_held = false;
        return;
    }

    camera_frame_t frame;
    if (!camera_grab(&frame, s_last_seq)) return;
    if (!frame.pixels || frame.width < 1 || frame.height < 1) {
        camera_release(&frame);
        return;
    }

    if (!s_frame_copy) {
        s_frame_copy = heap_caps_malloc(CAMERA_FRAME_W * CAMERA_FRAME_H * 2,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_frame_copy) s_frame_copy = malloc(CAMERA_FRAME_W * CAMERA_FRAME_H * 2);
    }
    if (!s_frame_copy || frame.width != CAMERA_FRAME_W || frame.height != CAMERA_FRAME_H) {
        camera_release(&frame);
        return;
    }
    memcpy(s_frame_copy, frame.pixels, CAMERA_FRAME_W * CAMERA_FRAME_H * 2);
    camera_release(&frame);
    frame.pixels = s_frame_copy;
    s_held = frame;
    s_have_held = true;
    s_last_seq = frame.seq;

    bind_preview(&frame);
    if (s_preview) lv_obj_remove_flag(s_preview, LV_OBJ_FLAG_HIDDEN);
}

void ui_camera_on_captured(void)
{
    s_shot_count += 1;
    (void)snapshot_review_from_held();
    refresh_shot_label();
    s_flash_until_us = esp_timer_get_time() + (int64_t)UI_CAMERA_FLASH_MS * 1000;
    if (s_flash && ui_page == PAGE_CAMERA) lv_obj_remove_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
    ESP_LOGI(TAG, "Capture flash, shots=%d", s_shot_count);
}

void ui_camera_toggle_review(void)
{
    if (ui_page != PAGE_CAMERA) return;
    if (!s_review_on) {
        /* Only a thumbnail registered by ui_camera_on_captured() (i.e. a capture
           that really succeeded) counts. A live preview frame is not a shot, so
           K1 must not turn s_held into a "last shot" here. */
        if (!s_review_buf) {
            if (s_review_hint) {
                ui_set_text(s_review_hint, "No shot yet — press K0");
                lv_obj_remove_flag(s_review_hint, LV_OBJ_FLAG_HIDDEN);
            }
            ESP_LOGI(TAG, "Review skipped (no thumbnail)");
            return;
        }
        s_review_on = true;
        if (s_preview) lv_obj_add_flag(s_preview, LV_OBJ_FLAG_HIDDEN);
        if (s_review_img) {
            apply_review_scale();
            lv_obj_remove_flag(s_review_img, LV_OBJ_FLAG_HIDDEN);
        }
        if (s_review_hint) {
            ui_set_text(s_review_hint, "Review — K1 back to live");
            lv_obj_remove_flag(s_review_hint, LV_OBJ_FLAG_HIDDEN);
        }
        if (s_overlay) lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
    } else {
        s_review_on = false;
        if (s_review_img) lv_obj_add_flag(s_review_img, LV_OBJ_FLAG_HIDDEN);
        if (s_review_hint) lv_obj_add_flag(s_review_hint, LV_OBJ_FLAG_HIDDEN);
        if (s_preview && s_have_held) lv_obj_remove_flag(s_preview, LV_OBJ_FLAG_HIDDEN);
        refresh_overlay(camera_state());
    }
    ESP_LOGI(TAG, "Review %s", s_review_on ? "on" : "off");
}

void ui_camera_cycle_fit(void)
{
    if (ui_page != PAGE_CAMERA) return;
    s_fill_mode = !s_fill_mode;
    apply_preview_scale();
    refresh_shot_label();
    ESP_LOGI(TAG, "Preview mode %s", s_fill_mode ? "fill" : "fit");
}

static void refresh_toggle_btn(lv_obj_t *btn, bool on)
{
    if (!btn) return;
    lv_obj_set_style_bg_color(btn, lv_color_hex(on ? 0x2E7D32 : 0x303030), 0);
}

static void orientation_changed(const char *what, bool on)
{
    refresh_toggle_btn(s_btn_mirror, s_mirror);
    refresh_toggle_btn(s_btn_flip, s_flip);
    refresh_toggle_btn(s_btn_rotate, s_rotate);
    /* Re-render the held frame immediately so the change is visible even if
       no new frame arrives (paused stream / same seq). */
    if (s_have_held && s_held.pixels && !s_review_on) bind_preview(&s_held);
    refresh_shot_label();
    ESP_LOGI(TAG, "Preview %s %s", what, on ? "on" : "off");
}

void ui_camera_toggle_mirror(void)
{
    s_mirror = !s_mirror;
    if (ui_page == PAGE_CAMERA) orientation_changed("mirror", s_mirror);
}

void ui_camera_toggle_flip(void)
{
    s_flip = !s_flip;
    if (ui_page == PAGE_CAMERA) orientation_changed("flip", s_flip);
}

void ui_camera_toggle_rotate(void)
{
    s_rotate = !s_rotate;
    if (ui_page == PAGE_CAMERA) orientation_changed("rotate90", s_rotate);
}

static void toggle_btn_cb(lv_event_t *e)
{
    void (*fn)(void) = (void (*)(void))lv_event_get_user_data(e);
    if (fn) fn();
}

static lv_obj_t *make_toggle_btn(const char *text, int x, void (*fn)(void))
{
    lv_obj_t *btn = lv_obj_create(ui_root);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, 44, 22);
    lv_obj_set_style_bg_opa(btn, LV_OPA_80, 0);
    lv_obj_set_style_radius(btn, 4, 0);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(btn, LV_ALIGN_TOP_RIGHT, x, UI_HEADER_H + 4);
    lv_obj_t *lbl = ui_label(btn, text, 12, 0xEEEEEE);
    lv_obj_clear_flag(lbl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(lbl);
    lv_obj_add_event_cb(btn, toggle_btn_cb, LV_EVENT_CLICKED, (void *)fn);
    return btn;
}

void ui_create_camera(void)
{
    if (ui_camera_timer) {
        lv_timer_delete(ui_camera_timer);
        ui_camera_timer = NULL;
    }
    s_have_held = false;
    s_last_seq = 0;
    s_preview = NULL;
    s_overlay = NULL;
    s_shot_label = NULL;
    s_review_img = NULL;
    s_review_hint = NULL;
    s_flash = NULL;
    s_btn_mirror = NULL;
    s_btn_flip = NULL;
    s_btn_rotate = NULL;
    s_flash_until_us = 0;
    s_review_on = false;
    /* Keep s_review_buf across page rebuilds so K1 can show the last shot. */

    /* Paper page + header tap = back (same pattern as Audio). Black stage below. */
    ui_page_header("Camera");

    lv_obj_t *stage = lv_obj_create(ui_root);
    lv_obj_remove_style_all(stage);
    lv_obj_set_size(stage, ui_screen_w, ui_screen_h - UI_HEADER_H);
    lv_obj_set_pos(stage, 0, UI_HEADER_H);
    lv_obj_set_style_bg_color(stage, lv_color_hex(0x101010), 0);
    lv_obj_set_style_bg_opa(stage, LV_OPA_COVER, 0);
    lv_obj_clear_flag(stage, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    s_preview = lv_image_create(ui_root);
    lv_obj_add_flag(s_preview, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_preview, LV_OBJ_FLAG_CLICKABLE);
    memset(&s_preview_dsc, 0, sizeof(s_preview_dsc));

    s_review_img = lv_image_create(ui_root);
    lv_obj_add_flag(s_review_img, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_review_img, LV_OBJ_FLAG_CLICKABLE);
    if (s_review_buf && s_review_w > 0 && s_review_h > 0) {
        ui_bind_rgb565(&s_review_dsc, s_review_buf, s_review_w, s_review_h);
        lv_image_set_src(s_review_img, &s_review_dsc);
        lv_obj_set_size(s_review_img, s_review_w, s_review_h);
    } else {
        memset(&s_review_dsc, 0, sizeof(s_review_dsc));
    }

    s_overlay = ui_label(ui_root, "Camera not ready — check GC0308 (J8)", 14, 0xEEEEEE);
    lv_obj_set_style_bg_color(s_overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_60, 0);
    lv_obj_set_style_pad_hor(s_overlay, 10, 0);
    lv_obj_set_style_pad_ver(s_overlay, 6, 0);
    lv_obj_set_style_radius(s_overlay, 4, 0);
    lv_obj_set_width(s_overlay, ui_screen_w - 2 * UI_MARGIN);
    lv_label_set_long_mode(s_overlay, LV_LABEL_LONG_WRAP);
    lv_obj_align(s_overlay, LV_ALIGN_CENTER, 0, 10);

    s_review_hint = ui_label(ui_root, "Review", 14, 0xEEEEEE);
    lv_obj_set_style_bg_color(s_review_hint, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_review_hint, LV_OPA_60, 0);
    lv_obj_set_style_pad_hor(s_review_hint, 8, 0);
    lv_obj_set_style_pad_ver(s_review_hint, 4, 0);
    lv_obj_set_style_radius(s_review_hint, 4, 0);
    lv_obj_align(s_review_hint, LV_ALIGN_TOP_MID, 0, UI_HEADER_H + 8);
    lv_obj_add_flag(s_review_hint, LV_OBJ_FLAG_HIDDEN);

    s_shot_label = ui_label(ui_root, "", 14, 0xEEEEEE);
    lv_obj_set_style_bg_color(s_shot_label, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_shot_label, LV_OPA_50, 0);
    lv_obj_set_style_pad_hor(s_shot_label, 6, 0);
    lv_obj_set_style_pad_ver(s_shot_label, 2, 0);
    lv_obj_set_style_radius(s_shot_label, 4, 0);
    lv_obj_align(s_shot_label, LV_ALIGN_BOTTOM_MID, 0, -8);
    refresh_shot_label();

    /* Compact tappable orientation row under the header (top-right). */
    s_btn_rotate = make_toggle_btn("R90", -4, ui_camera_toggle_rotate);
    s_btn_flip = make_toggle_btn("Flip", -52, ui_camera_toggle_flip);
    s_btn_mirror = make_toggle_btn("Mir", -100, ui_camera_toggle_mirror);
    refresh_toggle_btn(s_btn_mirror, s_mirror);
    refresh_toggle_btn(s_btn_flip, s_flip);
    refresh_toggle_btn(s_btn_rotate, s_rotate);

    s_flash = lv_obj_create(ui_root);
    lv_obj_remove_style_all(s_flash);
    lv_obj_set_size(s_flash, ui_screen_w, ui_screen_h);
    lv_obj_set_pos(s_flash, 0, 0);
    lv_obj_set_style_bg_color(s_flash, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(s_flash, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_flash, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_flash);

    refresh_overlay(camera_state());

    ui_camera_timer = lv_timer_create(camera_tick, UI_CAMERA_REFRESH_MS, NULL);
    ESP_LOGI(TAG, "Camera page (preview %d ms; keys owned by shell)", UI_CAMERA_REFRESH_MS);
}

/* Called by the LVGL shell after its image widgets have been deleted. */
void ui_camera_release_resources(void)
{
    lv_image_cache_drop(&s_preview_dsc);
    lv_image_cache_drop(&s_review_dsc);
    free(s_frame_copy); s_frame_copy = NULL;
    free(s_xform_buf); s_xform_buf = NULL; s_xform_cap = 0;
    free(s_review_buf); s_review_buf = NULL;
    s_review_w = s_review_h = 0;
    s_have_held = s_review_on = false;
    memset(&s_held, 0, sizeof(s_held));
    memset(&s_preview_dsc, 0, sizeof(s_preview_dsc));
    memset(&s_review_dsc, 0, sizeof(s_review_dsc));
}

unsigned ui_camera_remote_flags(void)
{
    return (s_mirror ? 1u : 0u) | (s_flip ? 2u : 0u) | (s_rotate ? 4u : 0u) |
           (s_fill_mode ? 8u : 0u) | (s_review_on ? 16u : 0u);
}
