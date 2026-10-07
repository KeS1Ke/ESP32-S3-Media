/* Feasibility spike: can LVGL 9.2 (the exact component the firmware uses) be
   built with MSVC for the host, driven without SDL, and rendered into a
   memory framebuffer? If yes, the BOX3 UI can run off-board. */
#include "lvgl.h"

#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define SIM_W 320
#define SIM_H 240

static uint16_t fb[SIM_W * SIM_H];
static uint16_t drawbuf[SIM_W * 40];

static uint32_t tick_cb(void) { return (uint32_t)GetTickCount64(); }

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    const int w = lv_area_get_width(area);
    for (int32_t y = area->y1; y <= area->y2; y++) {
        memcpy(&fb[y * SIM_W + area->x1], px_map, (size_t)w * 2);
        px_map += (size_t)w * 2;
    }
    lv_display_flush_ready(disp);
}

static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->state = LV_INDEV_STATE_RELEASED;
}

static void write_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", SIM_W, SIM_H);
    for (int i = 0; i < SIM_W * SIM_H; i++) {
        const uint16_t p = fb[i];
        const unsigned char rgb[3] = {
            (unsigned char)(((p >> 11) & 0x1F) * 255 / 31),
            (unsigned char)(((p >> 5) & 0x3F) * 255 / 63),
            (unsigned char)((p & 0x1F) * 255 / 31),
        };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main(void)
{
    lv_init();
    lv_tick_set_cb(tick_cb);

    lv_display_t *disp = lv_display_create(SIM_W, SIM_H);
    lv_display_set_buffers(disp, drawbuf, NULL, sizeof(drawbuf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_cb);

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0c1729), 0);
    lv_obj_t *label = lv_label_create(scr);
    lv_label_set_text(label, "BOX3 host render OK");
    lv_obj_set_style_text_color(label, lv_color_hex(0xf4f6ff), 0);
    lv_obj_center(label);

    for (int i = 0; i < 40; i++) {
        const uint32_t wait = lv_timer_handler();
        Sleep(wait > 20 ? 20 : wait);
    }

    write_ppm("spike_frame.ppm");
    printf("lvgl %d.%d.%d, %d objects, frame written\n", LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR,
           LVGL_VERSION_PATCH, (int)lv_obj_get_child_count(scr));
    return 0;
}
