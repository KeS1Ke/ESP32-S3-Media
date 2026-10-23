#include "ui_priv.h"
#include "remote_device.h"
#include "remote_control.h"
#include "plan_monitor.h"
#include "esp_system.h"
#include "esp_timer.h"
#include <string.h>

static esp_err_t remote_open(ui_page_t page, uint32_t module)
{
    if (module && !SETTINGS_MODULE_ON(ui_active_modules, module)) return ESP_ERR_INVALID_STATE;
    if (ui_page != page) { ui_page=page; ui_rebuild_requested=true; }
    return ESP_OK;
}

/* Only called from the LVGL owner, never from the HTTP task. */
static esp_err_t remote_execute(const remote_device_request_t *request)
{
    remote_device_action_t action=request->action;
    switch (action) {
    case DEVICE_WEATHER: return remote_open(PAGE_WEATHER,SETTINGS_MODULE_SETTING);
    case DEVICE_MENU: return remote_open(PAGE_MENU,0);
    case DEVICE_SETTING: return remote_open(PAGE_HOME,SETTINGS_MODULE_SETTING);
    case DEVICE_GALLERY: return remote_open(PAGE_GALLERY,SETTINGS_MODULE_GALLERY);
    case DEVICE_VIDEO: return remote_open(PAGE_VIDEO,SETTINGS_MODULE_VIDEO);
    case DEVICE_AUDIO: return remote_open(PAGE_AUDIO,SETTINGS_MODULE_AUDIO);
    case DEVICE_CAMERA: return remote_open(PAGE_CAMERA,SETTINGS_MODULE_CAMERA);
    case DEVICE_WIFI: return remote_open(PAGE_WIFI,SETTINGS_MODULE_SETTING);
    case DEVICE_PLANS: return remote_open(PAGE_PLANS,SETTINGS_MODULE_PLANS);
    case DEVICE_USAGE: return remote_open(PAGE_USAGE,SETTINGS_MODULE_PLANS);
    case DEVICE_MODULES: return remote_open(PAGE_MODULES,0);
    case DEVICE_BACK: ui_go_back(); return ESP_OK;
    default: break;
    }
    if (action >= DEVICE_GALLERY_PREV && action <= DEVICE_GALLERY_DELETE) {
        if (ui_page != PAGE_GALLERY || !media_ready() || !media_sd_ready()) return ESP_ERR_INVALID_STATE;
        if (action==DEVICE_GALLERY_DELETE)
            return request->target[0] && media_view_delete_target(request->target) ? ESP_OK : ESP_ERR_INVALID_STATE;
        if (action==DEVICE_GALLERY_ZOOM) {ui_gallery_zoom=request->value!=0;ui_gallery_apply_scale();}
        else media_view_step(action==DEVICE_GALLERY_NEXT ? 1 : -1);
        return ESP_OK;
    }
    if (action >= DEVICE_VIDEO_PREV && action <= DEVICE_VIDEO_PAUSE) {
        if (ui_page != PAGE_VIDEO || !media_ready() || !media_sd_ready()) return ESP_ERR_INVALID_STATE;
        media_view_info_t view;media_view_info(&view);
        if (!view.count) return ESP_ERR_INVALID_STATE;
        if (action==DEVICE_VIDEO_PREV || action==DEVICE_VIDEO_NEXT) media_view_step(action==DEVICE_VIDEO_NEXT ? 1 : -1);
        else if (!media_video_control(action==DEVICE_VIDEO_PLAY)) return ESP_ERR_INVALID_STATE;
        return ESP_OK;
    }
    if (action >= DEVICE_CAMERA_MIRROR && action <= DEVICE_CAMERA_REVIEW) {
        if (!SETTINGS_MODULE_ON(ui_active_modules,SETTINGS_MODULE_CAMERA)) return ESP_ERR_INVALID_STATE;
        if ((action==DEVICE_CAMERA_FIT || action==DEVICE_CAMERA_REVIEW) && ui_page!=PAGE_CAMERA) return ESP_ERR_INVALID_STATE;
        switch (action) {
        case DEVICE_CAMERA_MIRROR: ui_camera_toggle_mirror(); break;
        case DEVICE_CAMERA_FLIP: ui_camera_toggle_flip(); break;
        case DEVICE_CAMERA_ROTATE: ui_camera_toggle_rotate(); break;
        case DEVICE_CAMERA_FIT: ui_camera_cycle_fit(); break;
        case DEVICE_CAMERA_REVIEW: ui_camera_toggle_review(); break;
        default: break;
        }
        return ESP_OK;
    }
    if (action==DEVICE_AUTO_ROTATE || action==DEVICE_ACCENT || action==DEVICE_MODULE_MASK || action==DEVICE_RESTART) {
        settings_t settings={.auto_rotate=ui_auto_rotate,.accent_cyan=ui_accent_cyan,.modules=ui_modules};
        if (action==DEVICE_AUTO_ROTATE) settings.auto_rotate=request->value!=0;
        if (action==DEVICE_ACCENT) settings.accent_cyan=request->value!=0;
        if (action==DEVICE_MODULE_MASK) settings.modules=(uint32_t)request->value;
        esp_err_t error=settings_store_save_now(&settings);
        if (error!=ESP_OK) return error;
        ui_auto_rotate=settings.auto_rotate;ui_accent_cyan=settings.accent_cyan;ui_modules=settings.modules;
        if (action==DEVICE_RESTART) esp_restart();
        ui_rebuild_requested=true;
        return ESP_OK;
    }
    switch (action) {
    case DEVICE_WIFI_SCAN: return wifi_request(WIFI_CMD_SCAN);
    case DEVICE_WIFI_CONNECT: return wifi_request_connect(request->ssid,request->password);
    case DEVICE_WIFI_FORGET: return wifi_request(WIFI_CMD_FORGET);
    case DEVICE_WIFI_OFF: return wifi_request(WIFI_CMD_DISABLE);
    case DEVICE_WIFI_ON: return wifi_request(WIFI_CMD_ENABLE);
    case DEVICE_PLANS_REFRESH: return plan_monitor_refresh();
    case DEVICE_REMOTE_OFF: return remote_control_enable(false);
    default: return ESP_ERR_INVALID_ARG;
    }
}

void ui_remote_tick(void)
{
    remote_device_request_t request;
    bool handled=remote_device_take(&request);
    int error=ESP_OK;
    if (handled) {
        error=remote_execute(&request);
        plan_monitor_secure_zero(&request,sizeof(request));
    }
    static int64_t last_snapshot;
    int64_t now=esp_timer_get_time();
    if (!handled && now-last_snapshot<200000) return;
    last_snapshot=now;
    remote_device_state_t state={.ready=true,.page=ui_page,.auto_rotate=ui_auto_rotate,
        .accent_cyan=ui_accent_cyan,.gallery_zoom=ui_gallery_zoom,.modules=ui_modules,
        .active_modules=ui_active_modules,.camera_flags=(int)ui_camera_remote_flags()};
    if (ui_page==PAGE_GALLERY || ui_page==PAGE_VIDEO) {
        media_view_info_t view;media_view_info(&view);
        state.view_index=view.index;state.view_count=view.count;state.view_frame=view.frame_id;
        state.view_progress=view.progress;state.video_playing=view.playing;state.video_paused=view.paused;
        memcpy(state.view_name,view.name,sizeof(state.view_name));
        memcpy(state.view_detail,view.detail,sizeof(state.view_detail));
        if (ui_page==PAGE_GALLERY) media_view_delete_target_copy(state.delete_target,sizeof(state.delete_target));
    }
    remote_device_publish(&state);
    if (handled) remote_device_complete(error);
}
