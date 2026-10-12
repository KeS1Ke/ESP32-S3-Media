#include "ui_priv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "camera.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

/* Weak fallbacks for grab/release/info when host_camera / camera_stub are not
   linked yet. Strong definitions from those files win at link time. */
__attribute__((weak)) void camera_info(camera_info_t *out)
{
    if (!out) return;
    out->backend = "none";
    out->src_w = 0;
    out->src_h = 0;
    out->fps_x10 = 0;
}
__attribute__((weak)) bool camera_grab(camera_frame_t *out, uint32_t last_seq)
{
    (void)out;
    (void)last_seq;
    return false;
}
__attribute__((weak)) void camera_release(const camera_frame_t *frame) { (void)frame; }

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
static int s_shot_count;
static int64_t s_flash_until_us;
static bool s_fill_mode; /* false = letterbox/fit, true = crop/fill */
static bool s_review_on;
static uint16_t *s_review_buf;
static int s_review_w;
static int s_review_h;

static void release_held(void)
{
    if (!s_have_held) return;
    s_have_held = false;
    /* Shell may camera_close() before recreate; the held buffer is then invalid.
       Only release while the backend is still live. */
    const camera_state_t st = camera_state();
    if (st == CAMERA_STATE_STREAMING || st == CAMERA_STATE_OPENING) {
        camera_release(&s_held);
    }
}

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
        ui_set_text(s_overlay, "No camera — connect UVC to DOCK");
    }
}

static void refresh_shot_label(void)
{
    if (!s_shot_label) return;
    char text[40];
    snprintf(text, sizeof(text), "Shots %d  %s", s_shot_count, s_fill_mode ? "fill" : "fit");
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

static void camera_tick(lv_timer_t *timer)
{
    (void)timer;
    if (ui_page != PAGE_CAMERA) return;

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
        release_held();
        return;
    }

    camera_frame_t frame;
    if (!camera_grab(&frame, s_last_seq)) return;
    if (!frame.pixels || frame.width < 1 || frame.height < 1) {
        camera_release(&frame);
        return;
    }

    release_held();
    s_held = frame;
    s_have_held = true;
    s_last_seq = frame.seq;

    ui_bind_rgb565(&s_preview_dsc, frame.pixels, frame.width, frame.height);
    if (s_preview) {
        lv_image_set_src(s_preview, &s_preview_dsc);
        lv_obj_set_size(s_preview, frame.width, frame.height);
        apply_preview_scale();
        lv_obj_remove_flag(s_preview, LV_OBJ_FLAG_HIDDEN);
    }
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
        if (!s_review_buf && !snapshot_review_from_held()) {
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

void ui_create_camera(void)
{
    if (ui_camera_timer) {
        lv_timer_delete(ui_camera_timer);
        ui_camera_timer = NULL;
    }
    release_held();
    s_last_seq = 0;
    s_preview = NULL;
    s_overlay = NULL;
    s_shot_label = NULL;
    s_review_img = NULL;
    s_review_hint = NULL;
    s_flash = NULL;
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

    s_overlay = ui_label(ui_root, "No camera — connect UVC to DOCK", 14, 0xEEEEEE);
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
