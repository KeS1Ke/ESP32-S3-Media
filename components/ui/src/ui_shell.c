#include "ui_priv.h"

#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "box3_menu";

static const char *orientation_name(board_orient_t orientation)
{
    switch (orientation) {
    case BOARD_ORIENT_LANDSCAPE: return "landscape";
    case BOARD_ORIENT_PORTRAIT: return "portrait";
    case BOARD_ORIENT_LANDSCAPE_INV: return "landscape-inverted";
    case BOARD_ORIENT_PORTRAIT_INV: return "portrait-inverted";
    }
    return "unknown";
}


/* Physical keys — board reports down/up (or level) only; shell times long-press (~400 ms).
   Page map (ui-v4 / Buckhorn):
   Gallery: K0=back; K1/K2 short=prev/next, long=zoom
   Audio:   K0 short=play/pause, long=back; K1/K2 short=prev/next track, long=volume ±
   Menu:    K2=left, K1=right, K0=open focus; Home/Settings: K0=back */
#define UI_KEY_LONG_US 400000
#define UI_KEY_VOL_STEP 5

static void menu_focus_apply(void)
{
    if (ui_page != PAGE_MENU) return;
    if (ui_menu_focus < 0) ui_menu_focus = 0;
    if (ui_menu_focus > 3) ui_menu_focus = 3;
    for (int i = 0; i < 4; ++i) {
        lv_obj_t *btn = ui_menu_buttons[i];
        if (!btn) continue;
        if (i == ui_menu_focus) {
            lv_obj_set_style_outline_width(btn, 2, 0);
            lv_obj_set_style_outline_color(btn, lv_color_hex(UI_ACCENT), 0);
            lv_obj_set_style_outline_opa(btn, LV_OPA_80, 0);
            lv_obj_set_style_outline_pad(btn, 2, 0);
        } else {
            lv_obj_set_style_outline_width(btn, 0, 0);
        }
    }
}

static void keys_open_menu_index(int index)
{
    static const ui_page_t pages[4] = {PAGE_HOME, PAGE_GALLERY, PAGE_AUDIO, PAGE_SETTINGS};
    if (index < 0 || index > 3) return;
    ui_page = pages[index];
    ui_rebuild_requested = true;
}

static void keys_go_menu(void)
{
    if (ui_page == PAGE_MENU) return;
    ui_page = PAGE_MENU;
    ui_rebuild_requested = true;
}

static void keys_gallery_zoom(void)
{
    const media_view_t mode = media_view_get();
    if (mode == MEDIA_VIEW_TEXT) {
        media_view_page(1);
        return;
    }
    if (mode == MEDIA_VIEW_VIDEO) {
        media_view_play_toggle();
        return;
    }
    ui_gallery_zoom = !ui_gallery_zoom;
    if (ui_gallery_zoom_button) {
        ui_button_set_text(ui_gallery_zoom_button, ui_gallery_zoom ? "Fit" : "Zoom");
    }
    ui_gallery_apply_scale();
}

static void keys_volume_step(int delta)
{
    int v = media_audio_volume() + delta;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    ui_audio_volume = v;
    media_audio_set_volume(v);
    if (ui_audio_volume_label) {
        char text[16];
        snprintf(text, sizeof(text), "%d%%", v);
        ui_set_text(ui_audio_volume_label, text);
    }
}

static void keys_short(uint32_t bit)
{
    if (ui_page == PAGE_MENU) {
        if (bit == BOARD_KEY_K2) {
            ui_menu_focus = (ui_menu_focus + 3) % 4; /* left */
            menu_focus_apply();
        } else if (bit == BOARD_KEY_K1) {
            ui_menu_focus = (ui_menu_focus + 1) % 4; /* right */
            menu_focus_apply();
        } else if (bit == BOARD_KEY_K0) {
            keys_open_menu_index(ui_menu_focus);
        }
        return;
    }
    if (ui_page == PAGE_HOME || ui_page == PAGE_SETTINGS) {
        if (bit == BOARD_KEY_K0) keys_go_menu();
        return;
    }
    if (ui_page == PAGE_GALLERY) {
        if (bit == BOARD_KEY_K0) keys_go_menu();
        else if (bit == BOARD_KEY_K1) media_view_step(-1);
        else if (bit == BOARD_KEY_K2) media_view_step(1);
        return;
    }
    if (ui_page == PAGE_AUDIO) {
        if (bit == BOARD_KEY_K0) media_audio_toggle();
        else if (bit == BOARD_KEY_K1) media_audio_prev();
        else if (bit == BOARD_KEY_K2) media_audio_next();
    }
}

static void keys_long(uint32_t bit)
{
    if (ui_page == PAGE_GALLERY) {
        if (bit == BOARD_KEY_K1 || bit == BOARD_KEY_K2) keys_gallery_zoom();
        return;
    }
    if (ui_page == PAGE_AUDIO) {
        if (bit == BOARD_KEY_K0) keys_go_menu();
        else if (bit == BOARD_KEY_K1) keys_volume_step(-UI_KEY_VOL_STEP);
        else if (bit == BOARD_KEY_K2) keys_volume_step(UI_KEY_VOL_STEP);
    }
}

void ui_keys_tick(void)
{
    static uint32_t s_armed;
    static uint32_t s_long_done;
    static int64_t s_down_us[3];

    const uint32_t down = board_keys_poll();
    const uint32_t up = board_keys_released();
    const uint32_t level = board_keys_level();
    const int64_t now = esp_timer_get_time();
    const uint32_t bits[3] = {BOARD_KEY_K0, BOARD_KEY_K1, BOARD_KEY_K2};

    for (int i = 0; i < 3; ++i) {
        const uint32_t bit = bits[i];

        /* Gallery / Home / Settings: K0 is immediate back (no long-press). */
        if ((down & bit) && bit == BOARD_KEY_K0 &&
            (ui_page == PAGE_GALLERY || ui_page == PAGE_HOME || ui_page == PAGE_SETTINGS)) {
            keys_go_menu();
            s_armed &= ~bit;
            s_long_done &= ~bit;
            continue;
        }

        if (down & bit) {
            s_armed |= bit;
            s_long_done &= ~bit;
            s_down_us[i] = now;
            /* sim_ctl pulses: press edge with level never held → short click. */
            if (!(level & bit)) {
                keys_short(bit);
                s_armed &= ~bit;
            }
            continue;
        }

        if (!(s_armed & bit)) continue;

        if ((level & bit) && !(s_long_done & bit) && (now - s_down_us[i]) >= UI_KEY_LONG_US) {
            keys_long(bit);
            s_long_done |= bit;
        }

        if ((up & bit) || !(level & bit)) {
            if (!(s_long_done & bit)) keys_short(bit);
            s_armed &= ~bit;
            s_long_done &= ~bit;
        }
    }
}

void ui_show_page(void)
{
    lv_indev_reset(NULL, NULL);
    if (ui_home_timer) {
        lv_timer_delete(ui_home_timer);
        ui_home_timer = NULL;
    }
    memset(ui_home_labels, 0, sizeof(ui_home_labels));
    memset(ui_home_titles, 0, sizeof(ui_home_titles));
    memset(ui_menu_buttons, 0, sizeof(ui_menu_buttons));
    memset(ui_menu_icons, 0, sizeof(ui_menu_icons));
    if (ui_page != PAGE_GALLERY) media_view_halt();
    /* The clean below destroys the image objects, so whatever frame was on
       screen is gone and the media task may reuse that buffer at once. Entering
       the Gallery rebinds on the first refresh. */
    media_view_bound(-1);
    ui_gallery_image = ui_gallery_info_label = ui_gallery_zoom_button = NULL;
    ui_gallery_status = ui_gallery_mode_button = ui_gallery_prev_button = ui_gallery_next_button = ui_gallery_title_image = NULL;
    ui_audio_volume_label = ui_audio_time_label = ui_audio_play_button = NULL;
    ui_audio_prev_button = ui_audio_next_button = ui_audio_title_image = NULL;
    ui_audio_title_label = ui_audio_total_label = ui_audio_status_label = NULL;
    ui_audio_disc = ui_audio_progress = ui_audio_play_icon = NULL;
    ui_settings_auto_switch = NULL;
    lv_obj_clean(lv_screen_active());
    ui_root = lv_screen_active();
    lv_obj_clear_flag(ui_root, LV_OBJ_FLAG_SCROLLABLE);
    if (ui_page == PAGE_MENU) {
        ui_create_menu();
        menu_focus_apply();
        return;
    }
    /* All four button pages share one backdrop: a near-black navy at the top
       easing into a deep indigo at the bottom. */
    lv_obj_set_style_bg_color(ui_root, lv_color_hex(UI_BG_TOP), 0);
    lv_obj_set_style_bg_grad_color(ui_root, lv_color_hex(UI_BG_BOTTOM), 0);
    lv_obj_set_style_bg_grad_dir(ui_root, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(ui_root, LV_OPA_COVER, 0);
    switch (ui_page) {
    case PAGE_HOME: ui_create_home(); break;
    case PAGE_GALLERY: ui_create_gallery(); break;
    case PAGE_AUDIO: ui_create_audio(); break;
    case PAGE_SETTINGS: ui_create_settings(); break;
    default: ui_page = PAGE_MENU; ui_create_menu(); break;
    }
}

static bool orientation_apply(board_orient_t next)
{
    if (!board_lcd_wait_idle()) return false;
    const bool portrait = next == BOARD_ORIENT_PORTRAIT || next == BOARD_ORIENT_PORTRAIT_INV;
    const bool inverted = next == BOARD_ORIENT_LANDSCAPE_INV || next == BOARD_ORIENT_PORTRAIT_INV;
    esp_lcd_panel_handle_t panel = board_lcd_panel();
    /* A failed register write must not reset the board: the current pose is still
       usable, so log, report the failure and let the caller retry later. A partial
       swap/mirror pair (swap went through, mirror did not) is treated as a failure
       too, which is rare enough to be covered by the same log. */
    esp_err_t err = esp_lcd_panel_swap_xy(panel, !portrait);
    if (err == ESP_OK) {
        err = portrait ? esp_lcd_panel_mirror(panel, inverted, inverted)
                       : esp_lcd_panel_mirror(panel, !inverted, inverted);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Panel reconfiguration for %s failed (%s)", orientation_name(next), esp_err_to_name(err));
        return false;
    }
    ui_screen_w = portrait ? BOARD_LCD_NATIVE_WIDTH : BOARD_LCD_WIDTH;
    ui_screen_h = portrait ? BOARD_LCD_NATIVE_HEIGHT : BOARD_LCD_HEIGHT;
    lv_display_set_resolution(ui_display, ui_screen_w, ui_screen_h);
    ui_orientation = next;
    board_touch_set_orientation(next);
    ui_show_page();
    ESP_LOGI(TAG, "Orientation changed to %s (%dx%d)", orientation_name(next), ui_screen_w, ui_screen_h);
    return true;
}

static void apply_pending(void)
{
    if (!ui_rebuild_requested) return;
    ui_rebuild_requested = false;
    ui_show_page();
}

static void accel_changed(void)
{
    if (ui_page == PAGE_SETTINGS) ui_rebuild_requested = true;
}

static void lvgl_task(void *arg)
{
    (void)arg;
    int64_t last_sample = 0;
    int64_t last_recover = 0;
    int64_t candidate_since_us = 0;
    board_orient_t tracked_candidate = BOARD_ORIENT_LANDSCAPE;
    bool tracked_valid = false;
    while (true) {
        // Read touch before deciding to rotate, so a press during the previous delay is visible.
        uint32_t wait_ms = lv_timer_handler();
        ui_keys_tick();
        apply_pending();

        const int64_t now = esp_timer_get_time();
        if (!board_accel_ready() && now - last_recover >= 1000000) {
            last_recover = now;
            board_accel_recover();
            apply_pending();
        }
        if (board_accel_ready() && ui_auto_rotate && now - last_sample >= 100000) {
            last_sample = now;
            board_orient_t candidate = ui_orientation;
            if (board_accel_poll(&candidate)) {
                if (!tracked_valid || tracked_candidate != candidate) {
                    tracked_candidate = candidate;
                    tracked_valid = true;
                    candidate_since_us = now;
                } else if (now - candidate_since_us >= 400000 && candidate != ui_orientation) {
                    lv_indev_data_t fresh;
                    board_touch_read(NULL, &fresh);
                    if (!board_touch_pressed()) {
                        /* A failed panel reconfiguration keeps the current pose; restart
                           the stability window so the next try is another 400 ms away
                           instead of re-running the 50 ms idle wait every 100 ms. */
                        candidate_since_us = orientation_apply(candidate) ? 0 : now;
                    }
                }
            } else {
                candidate_since_us = 0;
                tracked_valid = false;
            }
            apply_pending();
        } else if (!ui_auto_rotate || !board_accel_ready()) {
            candidate_since_us = 0;
            tracked_valid = false;
            /* With auto rotate off nothing else polls the sensor, so Settings would
               keep showing Online after the chip dropped off the bus. One poll per
               second only refreshes the online flag; the pose result is discarded. */
            if (board_accel_ready() && !ui_auto_rotate && now - last_sample >= 1000000) {
                last_sample = now;
                board_orient_t ignored;
                board_accel_poll(&ignored);
                apply_pending();
            }
        }
        if (wait_ms < 10) wait_ms = 10;
        if (wait_ms > 100) wait_ms = 100;
        vTaskDelay(pdMS_TO_TICKS(wait_ms));
    }
}

/* Without this LVGL busy-waits on disp->flushing inside lv_timer_handler(), which
   starves the lower-priority media task (MP3 lookahead first) for the whole
   transfer. LVGL calls the callback once and then clears disp->flushing
   unconditionally, so the wait has to loop here rather than sleep once. */
static void flush_wait(lv_display_t *display)
{
    (void)display;
    board_lcd_flush_wait();
}

static void lvgl_tick(void *arg)
{
    (void)arg;
    lv_tick_inc(2);
}

void ui_start(void)
{
    ESP_ERROR_CHECK((size_t)(_binary_school_320x240_rgb565_end - _binary_school_320x240_rgb565_start) ==
                            BOARD_LCD_WIDTH * BOARD_LCD_HEIGHT * sizeof(uint16_t)
                        ? ESP_OK
                        : ESP_ERR_INVALID_SIZE);
    ESP_ERROR_CHECK((size_t)(_binary_school_240x320_rgb565_end - _binary_school_240x320_rgb565_start) ==
                            BOARD_LCD_NATIVE_WIDTH * BOARD_LCD_NATIVE_HEIGHT * sizeof(uint16_t)
                        ? ESP_OK
                        : ESP_ERR_INVALID_SIZE);

    /* Every menu icon is one 66x66 RGB565A8 blob: 66*66*2 bytes of colour followed
       by 66*66 bytes of alpha (assets/icons/make_icons.py). Checking the embedded
       length here catches an EMBED_FILES list that drifted from UI_ICON_EDGE before
       the menu ever draws. */
    static const struct {
        const char *name;
        const uint8_t *start;
        const uint8_t *end;
    } icon_assets[] = {
        {"home", _binary_icon_home_rgb565a8_start, _binary_icon_home_rgb565a8_end},
        {"gallery", _binary_icon_gallery_rgb565a8_start, _binary_icon_gallery_rgb565a8_end},
        {"audio", _binary_icon_audio_rgb565a8_start, _binary_icon_audio_rgb565a8_end},
        {"settings", _binary_icon_settings_rgb565a8_start, _binary_icon_settings_rgb565a8_end},
    };
    for (size_t i = 0; i < sizeof(icon_assets) / sizeof(icon_assets[0]); ++i) {
        const size_t bytes = (size_t)(icon_assets[i].end - icon_assets[i].start);
        if (bytes != UI_ICON_BYTES) {
            ESP_LOGE(TAG, "%s icon is %zu bytes, expected %d", icon_assets[i].name, bytes, UI_ICON_BYTES);
        }
        ESP_ERROR_CHECK(bytes == UI_ICON_BYTES ? ESP_OK : ESP_ERR_INVALID_SIZE);
    }

    /* The same guard for the Audio page's disc and its four transport glyphs
       (assets/vinyl/make_vinyl.py). A blob shorter than the edge length the page
       draws it with means LVGL reads past the end of the embedded file. */
    static const struct {
        const char *name;
        const uint8_t *start;
        const uint8_t *end;
        int expected;
    } vinyl_assets[] = {
        {"disc", _binary_disc_132_rgb565a8_start, _binary_disc_132_rgb565a8_end, UI_DISC_BYTES},
        {"disc-cyan", _binary_disc_132_cyan_rgb565a8_start, _binary_disc_132_cyan_rgb565a8_end,
         UI_DISC_BYTES},
        {"transport-prev", _binary_transport_prev_rgb565a8_start, _binary_transport_prev_rgb565a8_end,
         UI_TRANSPORT_ICON_BYTES},
        {"transport-play", _binary_transport_play_rgb565a8_start, _binary_transport_play_rgb565a8_end,
         UI_TRANSPORT_ICON_BYTES},
        {"transport-pause", _binary_transport_pause_rgb565a8_start, _binary_transport_pause_rgb565a8_end,
         UI_TRANSPORT_ICON_BYTES},
        {"transport-next", _binary_transport_next_rgb565a8_start, _binary_transport_next_rgb565a8_end,
         UI_TRANSPORT_ICON_BYTES},
    };
    for (size_t i = 0; i < sizeof(vinyl_assets) / sizeof(vinyl_assets[0]); ++i) {
        const size_t bytes = (size_t)(vinyl_assets[i].end - vinyl_assets[i].start);
        if (bytes != (size_t)vinyl_assets[i].expected) {
            ESP_LOGE(TAG, "%s asset is %zu bytes, expected %d", vinyl_assets[i].name, bytes,
                     vinyl_assets[i].expected);
        }
        ESP_ERROR_CHECK(bytes == (size_t)vinyl_assets[i].expected ? ESP_OK : ESP_ERR_INVALID_SIZE);
    }

    board_accel_on_changed(accel_changed);
    lv_init();
    ui_display = lv_display_create(BOARD_LCD_WIDTH, BOARD_LCD_HEIGHT);
    size_t buffer_size = BOARD_LCD_WIDTH * BOARD_LCD_DRAW_LINES * sizeof(lv_color16_t);
    void *buffer1 = board_lcd_alloc(buffer_size);
    void *buffer2 = board_lcd_alloc(buffer_size);
    ESP_ERROR_CHECK(buffer1 && buffer2 ? ESP_OK : ESP_ERR_NO_MEM);
    lv_display_set_buffers(ui_display, buffer1, buffer2, buffer_size, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_color_format(ui_display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(ui_display, board_lcd_flush);
    lv_display_set_flush_wait_cb(ui_display, flush_wait);
    board_lcd_bind(ui_display);

    const esp_timer_create_args_t tick_args = {.callback = lvgl_tick, .name = "lvgl_tick"};
    esp_timer_handle_t tick_timer;
    ESP_ERROR_CHECK(esp_timer_create(&tick_args, &tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, 2000));

    /* LVGL scans a title out over a whole refresh period while the media task may
       redraw its own title buffers underneath, so the UI binds this copy instead
       (media_audio_title_copy() / media_view_title_copy()). Sized for the largest
       title the media task publishes; see UI_TITLE_BUF_W in ui_priv.h. A failed
       allocation must not keep the task from starting, it only leaves the titles
       empty -- exactly what an unpublished title looks like today. */
    ui_audio_title_buf =
        heap_caps_malloc((size_t)UI_TITLE_BUF_W * UI_AUDIO_TITLE_BUF_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ui_view_title_buf =
        heap_caps_malloc((size_t)UI_TITLE_BUF_W * UI_VIEW_TITLE_BUF_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ui_audio_title_buf || !ui_view_title_buf) {
        ESP_LOGW(TAG, "title copies not allocated: titles stay empty");
    }

    ui_show_page();
    lv_timer_create(ui_refresh_media, 200, NULL);
    lv_indev_t *touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, board_touch_read);
    BaseType_t lvgl_started = xTaskCreate(lvgl_task, "lvgl", 10240, NULL, 5, NULL);
    if (lvgl_started != pdPASS) ESP_LOGE(TAG, "lvgl task not started");
    ESP_LOGI(TAG, "Menu ready: four icon buttons; touch CHSC5432 at 0x2E; orientation auto=%s",
             board_accel_ready() ? "on" : "off");
    ESP_LOGI(TAG, "Free PSRAM heap: %zu bytes", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}
