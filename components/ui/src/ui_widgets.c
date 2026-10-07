#include "ui_priv.h"

#include <string.h>

#include "esp_log.h"

static const char *TAG = "box3_menu";

lv_obj_t *ui_label(lv_obj_t *parent, const char *text, uint32_t size, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(label, size >= 28 ? &lv_font_montserrat_32 : &lv_font_montserrat_14, 0);
    return label;
}

void ui_set_text(lv_obj_t *label, const char *text)
{
    if (!label || !text) return;
    /* lv_label_set_text() re-measures the string and invalidates the widget even
       when it is handed the text already on screen. The refresh timer rewrites
       the Gallery status line and the audio clock every 200 ms, so most of those
       calls used to buy a relayout and a partial repaint for nothing. */
    const char *current = lv_label_get_text(label);
    if (current && strcmp(current, text) == 0) return;
    lv_label_set_text(label, text);
}

void ui_button_set_text(lv_obj_t *button, const char *text)
{
    if (!button) return;
    ui_set_text(lv_obj_get_child(button, 0), text);
}

/* A press should read as motion, not a colour swap: the transform and the fill
   fade over 120 ms instead of snapping between states. */
static const lv_style_prop_t press_props[] = { LV_STYLE_TRANSFORM_SCALE_X, LV_STYLE_TRANSFORM_SCALE_Y,
                                               LV_STYLE_BG_OPA,           LV_STYLE_BG_COLOR,
                                               LV_STYLE_BG_GRAD_COLOR,    LV_STYLE_PROP_INV };
static lv_style_transition_dsc_t press_transition = { press_props, NULL, lv_anim_path_ease_out, 120, 0 };

lv_obj_t *ui_button(lv_obj_t *parent, const char *text, int width, int height)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, width, height);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
    /* Ghost button: a hairline of accent on a translucent panel tint. */
    lv_obj_set_style_radius(button, height / 2, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(UI_PANEL), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_60, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_border_opa(button, LV_OPA_40, 0);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_text_color(button, lv_color_hex(UI_TEXT), 0);
    /* Pressed: sink a little and let the accent wash in. */
    lv_obj_set_style_bg_color(button, lv_color_hex(UI_ACCENT_DEEP), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_50, LV_STATE_PRESSED);
    lv_obj_set_style_transform_scale(button, 245, LV_STATE_PRESSED);
    lv_obj_set_style_transition(button, &press_transition, LV_STATE_PRESSED);
    lv_obj_set_style_transition(button, &press_transition, LV_STATE_DEFAULT);
    /* Disabled: quiet, no accent. */
    lv_obj_set_style_bg_opa(button, LV_OPA_30, LV_STATE_DISABLED);
    lv_obj_set_style_border_opa(button, LV_OPA_20, LV_STATE_DISABLED);
    lv_obj_t *label = ui_label(button, text, 14, UI_TEXT);
    lv_obj_set_style_text_color(label, lv_color_hex(UI_TEXT_MUTED), LV_STATE_DISABLED);
    lv_obj_center(label);
    return button;
}

lv_obj_t *ui_button_primary(lv_obj_t *parent, const char *text, int width, int height)
{
    lv_obj_t *button = ui_button(parent, text, width, height);
    lv_obj_set_style_bg_color(button, lv_color_hex(UI_ACCENT_DEEP), 0);
    lv_obj_set_style_bg_grad_color(button, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_bg_grad_dir(button, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(button, 0, 0);
    lv_obj_set_style_shadow_width(button, 16, 0);
    lv_obj_set_style_shadow_color(button, lv_color_hex(UI_ACCENT_DEEP), 0);
    lv_obj_set_style_shadow_opa(button, LV_OPA_30, 0);
    lv_obj_set_style_shadow_ofs_y(button, 4, 0);
    lv_obj_set_style_text_color(button, lv_color_hex(UI_INK), 0);
    lv_obj_set_style_text_color(button, lv_color_hex(UI_INK), LV_STATE_PRESSED);
    lv_obj_set_style_transform_scale(button, 243, LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(button, 8, LV_STATE_PRESSED);
    lv_obj_t *label = lv_obj_get_child(button, 0);
    if (label) {
        lv_obj_set_style_text_color(label, lv_color_hex(UI_INK), 0);
        lv_obj_set_style_text_color(label, lv_color_hex(UI_INK), LV_STATE_PRESSED);
    }
    return button;
}

/* Round transport-style control. Same press feel as ui_button(): sink 5% and let
   the accent wash in over 120 ms. */
lv_obj_t *ui_icon_button(lv_obj_t *parent, lv_image_dsc_t *dsc, const uint8_t *blob, int edge, int size,
                         bool primary)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, size, size);
    lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
    /* Ghost ring for the side steps, accent gradient for the main action. */
    lv_obj_set_style_border_width(button, primary ? 0 : 1, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_border_opa(button, LV_OPA_30, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(primary ? UI_ACCENT_DEEP : UI_PANEL), 0);
    lv_obj_set_style_bg_grad_color(button, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_bg_grad_dir(button, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(button, primary ? LV_OPA_COVER : LV_OPA_50, 0);
    lv_obj_set_style_shadow_width(button, primary ? 14 : 0, 0);
    lv_obj_set_style_shadow_color(button, lv_color_hex(UI_ACCENT_DEEP), 0);
    lv_obj_set_style_shadow_opa(button, LV_OPA_30, 0);
    lv_obj_set_style_shadow_ofs_y(button, 3, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(UI_ACCENT_DEEP), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_50, LV_STATE_PRESSED);
    lv_obj_set_style_transform_scale(button, primary ? 243 : 245, LV_STATE_PRESSED);
    lv_obj_set_style_transition(button, &press_transition, LV_STATE_PRESSED);
    lv_obj_set_style_transition(button, &press_transition, LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(button, LV_OPA_30, LV_STATE_DISABLED);
    lv_obj_set_style_border_opa(button, LV_OPA_20, LV_STATE_DISABLED);
    lv_obj_set_style_shadow_width(button, 0, LV_STATE_DISABLED);

    ui_bind_rgb565a8(dsc, blob, edge, edge);
    lv_obj_t *icon = lv_image_create(button);
    lv_image_set_src(icon, dsc);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(icon);
    return button;
}

lv_obj_t *ui_card(lv_obj_t *parent, int width, int height)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_size(card, width, height);
    lv_obj_set_style_radius(card, UI_CARD_RADIUS, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_PANEL), 0);
    lv_obj_set_style_bg_grad_color(card, lv_color_hex(UI_PANEL_DEEP), 0);
    lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_85, 0);
    /* Soft white hairline on top of the accent tint: reads as glass on the navy. */
    lv_obj_set_style_border_color(card, lv_color_hex(UI_HAIRLINE), 0);
    lv_obj_set_style_border_opa(card, LV_OPA_10, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_outline_width(card, 1, 0);
    lv_obj_set_style_outline_color(card, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_outline_opa(card, LV_OPA_20, 0);
    lv_obj_set_style_outline_pad(card, 0, 0);
    lv_obj_set_style_shadow_width(card, 22, 0);
    lv_obj_set_style_shadow_color(card, lv_color_hex(UI_SHADOW), 0);
    lv_obj_set_style_shadow_opa(card, LV_OPA_30, 0);
    lv_obj_set_style_shadow_ofs_y(card, 6, 0);
    lv_obj_set_style_pad_all(card, 10, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    return card;
}

/* ---- entrance motion ----
   Fade + a short rise, driven on style opacity/translate so no layout is
   touched and the refresh timers can keep re-aligning the widgets underneath. */
static void entrance_opa_cb(void *obj, int32_t value)
{
    lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)value, 0);
}

static void entrance_rise_cb(void *obj, int32_t value)
{
    lv_obj_set_style_translate_y((lv_obj_t *)obj, (lv_coord_t)value, 0);
}

void ui_entrance(lv_obj_t *obj, int dist, int delay)
{
    if (!obj) return;
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, obj);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
    lv_anim_set_duration(&anim, 220);
    lv_anim_set_delay(&anim, (uint32_t)delay);
    lv_anim_set_values(&anim, 0, 255);
    lv_anim_set_exec_cb(&anim, entrance_opa_cb);
    lv_anim_start(&anim);
    if (dist != 0) {
        lv_anim_init(&anim);
        lv_anim_set_var(&anim, obj);
        lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
        lv_anim_set_duration(&anim, 220);
        lv_anim_set_delay(&anim, (uint32_t)delay);
        lv_anim_set_values(&anim, dist, 0);
        lv_anim_set_exec_cb(&anim, entrance_rise_cb);
        lv_anim_start(&anim);
    }
}

static void back_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    ui_page = PAGE_MENU;
    ESP_LOGI(TAG, "Return to menu");
    ui_rebuild_requested = true;
}

void ui_page_header(const char *title)
{
    /* Round back control: matches the transport glyphs' circular language. */
    lv_obj_t *back = ui_button(ui_root, LV_SYMBOL_LEFT, 40, 40);
    lv_obj_set_style_radius(back, LV_RADIUS_CIRCLE, 0);
    lv_obj_align(back, LV_ALIGN_TOP_LEFT, 8, 7);
    lv_obj_add_event_cb(back, back_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *heading = ui_label(ui_root, title, 30, UI_TEXT);
    lv_obj_align(heading, LV_ALIGN_TOP_LEFT, 58, 10);
    /* Longer accent tick under the heading: reads as a section underline. */
    lv_obj_t *tick = lv_obj_create(ui_root);
    lv_obj_remove_style_all(tick);
    lv_obj_set_size(tick, 40, 3);
    lv_obj_align(tick, LV_ALIGN_TOP_LEFT, 60, 46);
    lv_obj_set_style_radius(tick, 2, 0);
    lv_obj_set_style_bg_color(tick, lv_color_hex(UI_ACCENT_DEEP), 0);
    lv_obj_set_style_bg_grad_color(tick, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_bg_grad_dir(tick, LV_GRAD_DIR_HOR, 0);
    lv_obj_set_style_bg_opa(tick, LV_OPA_COVER, 0);
    lv_obj_clear_flag(tick, LV_OBJ_FLAG_CLICKABLE);
    ui_entrance(back, 0, 0);
    ui_entrance(heading, 6, 30);
    ui_entrance(tick, 0, 60);
}

void ui_bind_rgb565(lv_image_dsc_t *desc, const uint16_t *pixels, int width, int height)
{
    /* Clear the descriptor first so reserved/padding fields are never stale. */
    memset(desc, 0, sizeof(*desc));
    desc->header.magic = LV_IMAGE_HEADER_MAGIC;
    desc->header.cf = LV_COLOR_FORMAT_RGB565;
    desc->header.flags = 0;
    desc->header.w = (uint32_t)width;
    desc->header.h = (uint32_t)height;
    desc->header.stride = (uint32_t)width * 2;
    desc->data_size = (uint32_t)width * height * 2;
    desc->data = (const uint8_t *)pixels;
}

void ui_bind_rgb565a8(lv_image_dsc_t *desc, const uint8_t *blob, int width, int height)
{
    /* Same shape as ui_bind_rgb565, plus the alpha plane the blob carries after
       the colour plane. LVGL derives the alpha stride as half the colour stride
       (lv_draw_sw_img.c), so the descriptor only has to state the colour stride. */
    memset(desc, 0, sizeof(*desc));
    desc->header.magic = LV_IMAGE_HEADER_MAGIC;
    desc->header.cf = LV_COLOR_FORMAT_RGB565A8;
    desc->header.flags = 0;
    desc->header.w = (uint32_t)width;
    desc->header.h = (uint32_t)height;
    desc->header.stride = (uint32_t)width * 2;
    desc->data_size = (uint32_t)width * height * 3;
    desc->data = blob;
}
