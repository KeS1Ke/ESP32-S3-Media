#include "remote_device.h"
#include <string.h>

remote_device_action_t remote_device_parse(const char *name, int value)
{
    static const struct {const char *name; remote_device_action_t action; int max;} actions[] = {
        {"weather",DEVICE_WEATHER,0},{"menu",DEVICE_MENU,0},{"setting",DEVICE_SETTING,0},{"gallery",DEVICE_GALLERY,0},
        {"video",DEVICE_VIDEO,0},{"audio",DEVICE_AUDIO,0},{"camera",DEVICE_CAMERA,0},
        {"wifi",DEVICE_WIFI,0},{"plans",DEVICE_PLANS,0},{"usage",DEVICE_USAGE,0},
        {"modules",DEVICE_MODULES,0},{"back",DEVICE_BACK,0},
        {"gallery_previous",DEVICE_GALLERY_PREV,0},{"gallery_next",DEVICE_GALLERY_NEXT,0},
        {"gallery_zoom",DEVICE_GALLERY_ZOOM,1},{"gallery_delete",DEVICE_GALLERY_DELETE,0},
        {"video_previous",DEVICE_VIDEO_PREV,0},{"video_next",DEVICE_VIDEO_NEXT,0},
        {"video_play",DEVICE_VIDEO_PLAY,0},{"video_pause",DEVICE_VIDEO_PAUSE,0},
        {"camera_mirror",DEVICE_CAMERA_MIRROR,0},{"camera_flip",DEVICE_CAMERA_FLIP,0},
        {"camera_rotate",DEVICE_CAMERA_ROTATE,0},{"camera_fit",DEVICE_CAMERA_FIT,0},
        {"camera_review",DEVICE_CAMERA_REVIEW,0},{"auto_rotate",DEVICE_AUTO_ROTATE,1},
        {"accent",DEVICE_ACCENT,1},{"module_mask",DEVICE_MODULE_MASK,63},
        {"restart",DEVICE_RESTART,0},{"wifi_scan",DEVICE_WIFI_SCAN,0},
        {"wifi_connect",DEVICE_WIFI_CONNECT,0},{"wifi_forget",DEVICE_WIFI_FORGET,0},
        {"wifi_off",DEVICE_WIFI_OFF,0},{"wifi_on",DEVICE_WIFI_ON,0},
        {"plans_refresh",DEVICE_PLANS_REFRESH,0},{"remote_off",DEVICE_REMOTE_OFF,0}
    };
    if (!name || value < 0) return DEVICE_NONE;
    for (unsigned i=0; i<sizeof(actions)/sizeof(actions[0]); ++i)
        if (!strcmp(name,actions[i].name)) return value <= actions[i].max ? actions[i].action : DEVICE_NONE;
    return DEVICE_NONE;
}
