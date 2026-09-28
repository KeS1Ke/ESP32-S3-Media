#pragma once

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"

void media_start(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t aw);

bool media_sd_ready(void);
bool media_audio_hw_ready(void);
void media_sd_summary(char *buffer, size_t length);

typedef struct {
    int state;
    int index;
    int count;
    int position_ms;
    int duration_ms;
    int title_id;
    const uint16_t *title_pixels;
    int title_w;
    int title_h;
    char detail[64];
} media_audio_info_t;

void media_audio_info(media_audio_info_t *out);
void media_audio_toggle(void);
void media_audio_next(void);
void media_audio_prev(void);
void media_audio_set_volume(int percent);
int media_audio_volume(void);
/* Box the UI can show for the track title. The media task wraps the text inside
   it and shrinks the glyphs until the whole name fits, so nothing is cut off. */
void media_title_area(int width, int height);

typedef enum { MEDIA_VIEW_PICTURE = 0, MEDIA_VIEW_VIDEO = 1, MEDIA_VIEW_TEXT = 2 } media_view_t;

typedef struct {
    media_view_t mode;
    int index;
    int count;
    int page;
    int pages;
    bool playing;
    bool paused;
    int frame_id;
    int title_id;
    const uint16_t *pixels;
    int width;
    int height;
    const uint16_t *title_pixels;
    int title_w;
    int title_h;
    char detail[72];
} media_view_info_t;

media_view_t media_view_get(void);
void media_view_info(media_view_info_t *out);
void media_view_request(int box_w, int box_h);
void media_view_step(int delta);
void media_view_cycle(void);
void media_view_page(int delta);
void media_view_play_toggle(void);
void media_view_halt(void);
/* UI reports which frame id it currently displays, or -1 when none. The media
   task will not overwrite the buffer holding that id. */
void media_view_bound(int frame_id);
