#include "ui_priv.h"
#include "remote_control.h"
#include "remote_reminder.h"
#include "esp_timer.h"
#include <stdio.h>

LV_FONT_DECLARE(weather_font); /* Existing embedded font includes simplified Chinese. */
static lv_obj_t *panel;
static int64_t expires;

static void dismiss(lv_event_t *event)
{
    (void)event;
    if (panel) lv_obj_delete(panel);
    panel = NULL;
}

void ui_reminder_tick(void)
{
    remote_status_t state;
    remote_control_status(&state);
    if (!state.enabled || !state.running || !state.paired) { dismiss(NULL); return; }
    int64_t now = esp_timer_get_time();
    if (panel) {
        /* Top-layer objects survive page rebuilds and rotation. */
        lv_obj_set_size(panel, ui_screen_w - 24, ui_screen_h - 24);
        lv_obj_center(panel);
        if (now < expires) return;
        dismiss(NULL);
    }
    remote_reminder_t item;
    if (!remote_reminder_take(&item)) return;
    panel = ui_card(lv_layer_top(), ui_screen_w - 24, ui_screen_h - 24);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(panel, 12, 0);
    lv_obj_set_style_pad_row(panel, 8, 0);
    lv_obj_center(panel);
    ui_label(panel, "DSH task completed", 14, UI_ACCENT);
    lv_obj_t *title = ui_label(panel, item.title, 14, UI_TEXT);
    lv_obj_set_style_text_font(title, &weather_font, 0);
    lv_obj_set_width(title, LV_PCT(100));
    lv_obj_set_height(title, 38);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_t *message = ui_label(panel, item.message, 14, UI_TEXT_DIM);
    lv_obj_set_style_text_font(message, &weather_font, 0);
    lv_obj_set_width(message, LV_PCT(100));
    lv_obj_set_height(message, 0);
    lv_obj_set_flex_grow(message, 1);
    lv_label_set_long_mode(message, LV_LABEL_LONG_DOT);
    lv_obj_t *button = ui_button(panel, "Dismiss / Next", 150, 32);
    lv_obj_add_event_cb(button, dismiss, LV_EVENT_CLICKED, NULL);
    if (item.sound && !media_notification_sound()) {
        /* Text delivery still succeeds when the media module/speaker is offline. */
        ui_label(panel, "Speaker unavailable", 14, UI_TEXT_MUTED);
    }
    expires = now + 10000000;
}
