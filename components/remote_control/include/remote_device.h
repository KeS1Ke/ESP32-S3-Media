#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Shared mailbox only; HTTP never calls LVGL or mutates UI globals. */
typedef enum {
    DEVICE_NONE, DEVICE_MENU, DEVICE_SETTING, DEVICE_GALLERY, DEVICE_VIDEO,
    DEVICE_AUDIO, DEVICE_CAMERA, DEVICE_WIFI, DEVICE_PLANS, DEVICE_USAGE,
    DEVICE_MODULES, DEVICE_BACK, DEVICE_GALLERY_PREV, DEVICE_GALLERY_NEXT,
    DEVICE_GALLERY_ZOOM, DEVICE_GALLERY_DELETE, DEVICE_VIDEO_PREV, DEVICE_VIDEO_NEXT,
    DEVICE_VIDEO_PLAY, DEVICE_VIDEO_PAUSE, DEVICE_CAMERA_MIRROR, DEVICE_CAMERA_FLIP,
    DEVICE_CAMERA_ROTATE, DEVICE_CAMERA_FIT, DEVICE_CAMERA_REVIEW,
    DEVICE_AUTO_ROTATE, DEVICE_ACCENT, DEVICE_MODULE_MASK, DEVICE_RESTART,
    DEVICE_WIFI_SCAN, DEVICE_WIFI_CONNECT, DEVICE_WIFI_FORGET, DEVICE_WIFI_OFF,
    DEVICE_WIFI_ON, DEVICE_PLANS_REFRESH, DEVICE_REMOTE_OFF, DEVICE_WEATHER
} remote_device_action_t;
typedef struct {
    remote_device_action_t action;
    int value;
    char ssid[33], password[65];
    char target[288]; /* Exact gallery path from the latest snapshot, delete only. */
} remote_device_request_t;
typedef struct {
    bool ready, busy, auto_rotate, accent_cyan, gallery_zoom;
    int page, camera_flags, view_index, view_count, view_frame, view_progress;
    bool video_playing, video_paused;
    uint32_t modules, active_modules, sequence;
    int error;
    char view_name[64], view_detail[72], delete_target[288];
} remote_device_state_t;
remote_device_action_t remote_device_parse(const char *name, int value);
bool remote_device_submit(const remote_device_request_t *request, uint32_t *sequence);
bool remote_device_take(remote_device_request_t *request);
void remote_device_complete(int error);
void remote_device_publish(const remote_device_state_t *state);
void remote_device_snapshot(remote_device_state_t *state);
void remote_device_cancel(void);
