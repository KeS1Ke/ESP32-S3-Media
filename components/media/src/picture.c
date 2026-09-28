#include "media_internal.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "tjpgd.h"
#include "pngle.h"

static const char *TAG = "box3_pic";
static const uint16_t BACK = (uint16_t)(((0x0C & 0xF8) << 8) | ((0x17 & 0xFC) << 3) | (0x29 >> 3));

static uint16_t pack_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static void fit_box(int src_w, int src_h, int box_w, int box_h, int *out_w, int *out_h)
{
    if (src_w < 1) src_w = 1;
    if (src_h < 1) src_h = 1;
    if (box_w < 1) box_w = 1;
    if (box_h < 1) box_h = 1;
    if (box_w > MEDIA_MAX_W) box_w = MEDIA_MAX_W;
    if (box_h > MEDIA_MAX_H) box_h = MEDIA_MAX_H;
    uint32_t sx = (uint32_t)box_w * 256U / (uint32_t)src_w;
    uint32_t sy = (uint32_t)box_h * 256U / (uint32_t)src_h;
    uint32_t scale = sx < sy ? sx : sy;
    int w = (int)((uint32_t)src_w * scale / 256U);
    int h = (int)((uint32_t)src_h * scale / 256U);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (w > box_w) w = box_w;
    if (h > box_h) h = box_h;
    *out_w = w;
    *out_h = h;
}

static void fill_rect(uint16_t *dst, int dst_w, int dst_h, int x0, int y0, int x1, int y1, uint16_t color)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > dst_w) x1 = dst_w;
    if (y1 > dst_h) y1 = dst_h;
    for (int y = y0; y < y1; ++y) {
        uint16_t *row = dst + y * dst_w;
        for (int x = x0; x < x1; ++x) row[x] = color;
    }
}

static bool same_ext(const char *ext, const char *want)
{
    if (!ext) return false;
    while (*ext && *want) {
        char a = *ext >= 'A' && *ext <= 'Z' ? (char)(*ext + 32) : *ext;
        char b = *want >= 'A' && *want <= 'Z' ? (char)(*want + 32) : *want;
        if (a != b) return false;
        ++ext;
        ++want;
    }
    return *ext == 0 && *want == 0;
}

typedef struct {
    FILE *fp;
    long end_pos;
    uint16_t *dst;
    int dst_w;
    int dst_h;
    int map_w;
    int map_h;
    int ticks;
    bool abort;
} jpeg_job_t;

static uint8_t *jpeg_pool(void)
{
    static uint8_t *pool;
    if (!pool) pool = heap_caps_malloc(32 * 1024, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!pool) pool = heap_caps_malloc(32 * 1024, MALLOC_CAP_8BIT);
    return pool;
}

static size_t jpeg_read(JDEC *decoder, uint8_t *buffer, size_t length)
{
    jpeg_job_t *job = decoder->device;
    long pos = ftell(job->fp);
    if (pos < 0 || pos >= job->end_pos) return 0;
    if ((long)length > job->end_pos - pos) length = (size_t)(job->end_pos - pos);
    return fread(buffer, 1, length, job->fp);
}

static int jpeg_write(JDEC *decoder, void *bitmap, JRECT *rect)
{
    jpeg_job_t *job = decoder->device;
    if ((++job->ticks & 15) == 0) {
        media_idle_slice();
        if (media_should_yield()) job->abort = true;
    }
    if (job->abort || job->map_w < 1 || job->map_h < 1) return 0;
    const uint16_t *pixels = bitmap;
    int width = rect->right - rect->left + 1;
    int height = rect->bottom - rect->top + 1;
    if (width <= 0 || height <= 0) return 1;
    for (int iy = 0; iy < height; ++iy) {
        int sy = rect->top + iy;
        int y0 = sy * job->dst_h / job->map_h;
        int y1 = (sy + 1) * job->dst_h / job->map_h;
        if (y1 <= y0) y1 = y0 + 1;
        for (int ix = 0; ix < width; ++ix) {
            int sx = rect->left + ix;
            int x0 = sx * job->dst_w / job->map_w;
            int x1 = (sx + 1) * job->dst_w / job->map_w;
            if (x1 <= x0) x1 = x0 + 1;
            fill_rect(job->dst, job->dst_w, job->dst_h, x0, y0, x1, y1, pixels[iy * width + ix]);
        }
    }
    return 1;
}

bool jpeg_decode_span(FILE *fp, long end_pos, uint16_t *dst, int box_w, int box_h, int *out_w, int *out_h)
{
    uint8_t *pool = jpeg_pool();
    if (!pool || !fp || !dst) return false;
    jpeg_job_t job = {.fp = fp, .end_pos = end_pos, .dst = dst};
    static JDEC decoder;
    memset(&decoder, 0, sizeof(decoder));
    JRESULT result = jd_prepare(&decoder, jpeg_read, pool, 32 * 1024, &job);
    if (result != JDR_OK || decoder.width == 0 || decoder.height == 0) return false;
    uint8_t scale = 0;
    while (scale < 3 && ((decoder.width >> scale) > box_w * 2 || (decoder.height >> scale) > box_h * 2)) scale++;
    job.map_w = decoder.width >> scale;
    job.map_h = decoder.height >> scale;
    if (job.map_w < 1) job.map_w = 1;
    if (job.map_h < 1) job.map_h = 1;
    fit_box(job.map_w, job.map_h, box_w, box_h, &job.dst_w, &job.dst_h);
    for (int i = 0; i < job.dst_w * job.dst_h; ++i) dst[i] = BACK;
    result = jd_decomp(&decoder, jpeg_write, scale);
    if (job.abort || result == JDR_INTR) return false;
    if (result != JDR_OK) return false;
    *out_w = job.dst_w;
    *out_h = job.dst_h;
    return true;
}

/* pngle's draw callback fires once per pixel, so it cannot yield every N pixels:
   one media_idle_slice() with no audio playing is vTaskDelay(1) and, at
   FREERTOS_HZ=100, a full 10 ms. At one slice per 256 px a 320x240 PNG would
   sleep ~3 s (1080p ~80 s), while audio only needs a refill every ~26 ms and the
   I2S DMA ring absorbs that jitter. Gate the slice on elapsed time instead, and
   keep polling the cheap atomic yield request on every tick so a stop or view
   command still aborts within a few hundred pixels. */
#define PNG_SLICE_INTERVAL_US 20000

typedef struct {
    uint16_t *dst;
    int box_w;
    int box_h;
    int src_w;
    int src_h;
    int out_w;
    int out_h;
    int ticks;
    int64_t last_slice_us;
    bool abort;
    bool done;
} png_job_t;

static void png_init(pngle_t *pngle, uint32_t width, uint32_t height)
{
    png_job_t *job = pngle_get_user_data(pngle);
    job->src_w = (int)width;
    job->src_h = (int)height;
    fit_box(job->src_w, job->src_h, job->box_w, job->box_h, &job->out_w, &job->out_h);
    for (int i = 0; i < job->out_w * job->out_h; ++i) job->dst[i] = BACK;
}

/* pngle fires this after the IEND chunk's CRC verifies, so a truncated or corrupt
   file never reaches it. */
static void png_done(pngle_t *pngle)
{
    png_job_t *job = pngle_get_user_data(pngle);
    job->done = true;
}

static void png_draw(pngle_t *pngle, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint8_t rgba[4])
{
    png_job_t *job = pngle_get_user_data(pngle);
    if ((++job->ticks & 255) == 0) {
        int64_t now = esp_timer_get_time();
        if (now - job->last_slice_us >= PNG_SLICE_INTERVAL_US) {
            job->last_slice_us = now;
            media_idle_slice();
        }
        if (media_should_yield()) job->abort = true;
    }
    if (job->abort || job->src_w < 1 || job->src_h < 1 || rgba[3] < 128) return;
    uint16_t color = pack_rgb(rgba[0], rgba[1], rgba[2]);
    uint32_t x1 = x + (w ? w : 1);
    uint32_t y1 = y + (h ? h : 1);
    int dx0 = (int)(x * (uint32_t)job->out_w / (uint32_t)job->src_w);
    int dx1 = (int)(x1 * (uint32_t)job->out_w / (uint32_t)job->src_w);
    int dy0 = (int)(y * (uint32_t)job->out_h / (uint32_t)job->src_h);
    int dy1 = (int)(y1 * (uint32_t)job->out_h / (uint32_t)job->src_h);
    if (dx1 <= dx0) dx1 = dx0 + 1;
    if (dy1 <= dy0) dy1 = dy0 + 1;
    fill_rect(job->dst, job->out_w, job->out_h, dx0, dy0, dx1, dy1, color);
}

static bool decode_png(FILE *fp, uint16_t *dst, int box_w, int box_h, int *out_w, int *out_h, char *info, size_t info_len)
{
    pngle_t *pngle = pngle_new();
    if (!pngle) return false;
    png_job_t job = {.dst = dst, .box_w = box_w, .box_h = box_h};
    pngle_set_user_data(pngle, &job);
    pngle_set_init_callback(pngle, png_init);
    pngle_set_draw_callback(pngle, png_draw);
    pngle_set_done_callback(pngle, png_done);
    uint8_t buffer[4096];
    int remain = 0;
    bool ok = true;
    while (!job.abort) {
        int read = (int)fread(buffer + remain, 1, sizeof(buffer) - (size_t)remain, fp);
        if (read < 0) read = 0;
        if (read == 0 && remain == 0) break;
        int fed = pngle_feed(pngle, buffer, (size_t)(remain + read));
        if (fed < 0) {
            ok = false;
            break;
        }
        remain = remain + read - fed;
        if (remain > 0 && fed > 0) memmove(buffer, buffer + fed, (size_t)remain);
        if (fed == 0 && remain + read >= (int)sizeof(buffer)) {
            ok = false;
            break;
        }
        if (read == 0 && fed == 0) break;
        int64_t now = esp_timer_get_time();
        if (now - job.last_slice_us >= PNG_SLICE_INTERVAL_US) {
            job.last_slice_us = now;
            media_idle_slice();
        }
        if (media_should_yield()) job.abort = true;
    }
    if (job.abort) ok = false;
    if (ok && job.done && job.out_w > 0) {
        *out_w = job.out_w;
        *out_h = job.out_h;
        snprintf(info, info_len, "PNG %dx%d", job.src_w, job.src_h);
    }
    pngle_destroy(pngle);
    /* EOF alone only means the feed loop ran out of file. Require the IEND chunk
       the done callback saw, so a truncated PNG that got past IHDR fails. */
    return ok && job.done && job.out_w > 0;
}

static bool decode_bmp(FILE *fp, uint16_t *dst, int box_w, int box_h, int *out_w, int *out_h, char *info, size_t info_len)
{
    uint8_t header[54];
    if (fread(header, 1, 54, fp) != 54 || header[0] != 'B' || header[1] != 'M') return false;
    uint32_t pixel_off = (uint32_t)header[10] | ((uint32_t)header[11] << 8) | ((uint32_t)header[12] << 16) | ((uint32_t)header[13] << 24);
    int32_t width = (int32_t)((uint32_t)header[18] | ((uint32_t)header[19] << 8) | ((uint32_t)header[20] << 16) | ((uint32_t)header[21] << 24));
    int32_t height = (int32_t)((uint32_t)header[22] | ((uint32_t)header[23] << 8) | ((uint32_t)header[24] << 16) | ((uint32_t)header[25] << 24));
    uint16_t bits = (uint16_t)(header[28] | (header[29] << 8));
    uint32_t compression = (uint32_t)header[30] | ((uint32_t)header[31] << 8) | ((uint32_t)header[32] << 16) | ((uint32_t)header[33] << 24);
    bool bottom_up = height > 0;
    if (height == INT32_MIN) return false; /* -INT32_MIN is signed-overflow UB */
    if (height < 0) height = -height;
    if (width < 1 || height < 1 || width > 8000 || height > 8000 || compression != 0) return false;
    if (bits != 16 && bits != 24 && bits != 32) return false;
    /* The pixel-offset field is a free-running uint32 from the file. The seek target
       is computed in 64 bits and checked against the real file length and LONG_MAX
       before the long cast, so a huge offset cannot overflow the signed addition. */
    if (fseek(fp, 0, SEEK_END) != 0) return false;
    long file_len = ftell(fp);
    if (file_len < 0) return false;
    int dst_w = 0, dst_h = 0;
    fit_box(width, height, box_w, box_h, &dst_w, &dst_h);
    for (int i = 0; i < dst_w * dst_h; ++i) dst[i] = BACK;
    int row_bytes = ((width * bits + 31) / 32) * 4;
    uint8_t *row = heap_caps_malloc((size_t)row_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!row) return false;
    for (int y = 0; y < dst_h; ++y) {
        if ((y & 7) == 0) {
            media_idle_slice();
            if (media_should_yield()) {
                heap_caps_free(row);
                return false;
            }
        }
        int source_y = y * height / dst_h;
        if (bottom_up) source_y = height - 1 - source_y;
        int64_t off = (int64_t)pixel_off + (int64_t)source_y * row_bytes;
        if (off > (int64_t)file_len || off > (int64_t)LONG_MAX) {
            heap_caps_free(row);
            return false;
        }
        if (fseek(fp, (long)off, SEEK_SET) != 0 ||
            fread(row, 1, (size_t)row_bytes, fp) != (size_t)row_bytes) {
            heap_caps_free(row);
            return false;
        }
        for (int x = 0; x < dst_w; ++x) {
            int source_x = x * width / dst_w;
            uint16_t color = BACK;
            if (bits == 24) {
                const uint8_t *p = row + source_x * 3;
                color = pack_rgb(p[2], p[1], p[0]);
            } else if (bits == 32) {
                const uint8_t *p = row + source_x * 4;
                color = pack_rgb(p[2], p[1], p[0]);
            } else {
                /* BI_RGB 16bpp is RGB555, not the native RGB565 layout: expand the
                   5:5:5 fields and replicate the green high bits into the low bit. */
                uint16_t packed = (uint16_t)(row[source_x * 2] | (row[source_x * 2 + 1] << 8));
                uint16_t r = (packed >> 10) & 31;
                uint16_t g = (packed >> 5) & 31;
                uint16_t b = packed & 31;
                color = (uint16_t)((r << 11) | (g << 6) | (g >> 4) | b);
            }
            dst[y * dst_w + x] = color;
        }
    }
    heap_caps_free(row);
    *out_w = dst_w;
    *out_h = dst_h;
    snprintf(info, info_len, "BMP %ldx%ld", (long)width, (long)height);
    return true;
}

bool image_decode_file(const char *path, uint16_t *dst, int box_w, int box_h, int *out_w, int *out_h,
                       char *info, size_t info_len)
{
    const char *dot = strrchr(path, '.');
    const char *ext = dot ? dot + 1 : "";
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        snprintf(info, info_len, "Cannot open");
        return false;
    }
    bool ok = false;
    if (same_ext(ext, "png")) ok = decode_png(fp, dst, box_w, box_h, out_w, out_h, info, info_len);
    else if (same_ext(ext, "jpg") || same_ext(ext, "jpeg")) {
        if (fseek(fp, 0, SEEK_END) == 0) {
            long end = ftell(fp);
            fseek(fp, 0, SEEK_SET);
            ok = jpeg_decode_span(fp, end, dst, box_w, box_h, out_w, out_h);
            if (ok) snprintf(info, info_len, "JPEG %dx%d", *out_w, *out_h);
        }
    } else if (same_ext(ext, "bmp")) ok = decode_bmp(fp, dst, box_w, box_h, out_w, out_h, info, info_len);
    else snprintf(info, info_len, "Unsupported picture");
    if (!ok && info[0] == 0) snprintf(info, info_len, "Cannot decode");
    fclose(fp);
    if (!ok) ESP_LOGW(TAG, "Picture decode failed: %s", path);
    return ok;
}
