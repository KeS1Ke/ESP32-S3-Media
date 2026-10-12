/* capture.c — save a camera still into /sdcard/DCIM/IMG_NNNN.{JPG,BMP}.
   萨尼娅. JPEG is written as-is; RGB565 becomes a 24-bit BMP (host fallback and
   target path when no JPEG encoder is linked). Numbering is max existing + 1. */
#include "media.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "esp_log.h"

static const char *TAG = "box3_capture";

#define CAPTURE_DIR "/sdcard/DCIM"
#define CAPTURE_PREFIX "IMG_"
#define CAPTURE_NUM_WIDTH 4

static int parse_img_number(const char *name)
{
    /* IMG_NNNN.ext — case-insensitive prefix, exactly 4 digits, then a dot. */
    if (strncasecmp(name, CAPTURE_PREFIX, 4) != 0) return -1;
    const char *p = name + 4;
    int n = 0;
    int digits = 0;
    while (digits < CAPTURE_NUM_WIDTH && p[digits] >= '0' && p[digits] <= '9') {
        n = n * 10 + (p[digits] - '0');
        ++digits;
    }
    if (digits != CAPTURE_NUM_WIDTH || p[digits] != '.') return -1;
    const char *ext = p + digits + 1;
    if (strcasecmp(ext, "jpg") != 0 && strcasecmp(ext, "jpeg") != 0 && strcasecmp(ext, "bmp") != 0) {
        return -1;
    }
    return n;
}

static int next_img_number(void)
{
    DIR *dir = opendir(CAPTURE_DIR);
    int max_n = 0;
    if (!dir) return 1;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        int n = parse_img_number(entry->d_name);
        if (n > max_n) max_n = n;
    }
    closedir(dir);
    if (max_n >= 9999) return 9999;
    return max_n + 1;
}

static esp_err_t ensure_dcim(void)
{
    struct stat st;
    if (stat(CAPTURE_DIR, &st) == 0) {
        if (S_ISDIR(st.st_mode)) return ESP_OK;
        ESP_LOGE(TAG, "%s exists but is not a directory", CAPTURE_DIR);
        return ESP_ERR_INVALID_STATE;
    }
    if (mkdir(CAPTURE_DIR, 0775) != 0 && errno != EEXIST) {
        ESP_LOGE(TAG, "mkdir %s failed: errno=%d", CAPTURE_DIR, errno);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t write_jpeg(const char *path, const uint8_t *data, size_t len)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        ESP_LOGE(TAG, "open %s failed: errno=%d", path, errno);
        return ESP_FAIL;
    }
    size_t wrote = fwrite(data, 1, len, fp);
    int err = ferror(fp);
    fclose(fp);
    if (wrote != len || err) {
        ESP_LOGE(TAG, "write %s failed (%zu/%zu)", path, wrote, len);
        remove(path);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xff);
    p[1] = (uint8_t)((v >> 8) & 0xff);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xff);
    p[1] = (uint8_t)((v >> 8) & 0xff);
    p[2] = (uint8_t)((v >> 16) & 0xff);
    p[3] = (uint8_t)((v >> 24) & 0xff);
}

/* RGB565 little-endian → 24-bit BMP (BGR, bottom-up, 4-byte row pad). */
static esp_err_t write_bmp_rgb565(const char *path, const uint16_t *pixels, int width, int height)
{
    if (!pixels || width <= 0 || height <= 0) return ESP_ERR_INVALID_ARG;
    const int row_bytes = width * 3;
    const int stride = (row_bytes + 3) & ~3;
    const uint32_t pixel_bytes = (uint32_t)stride * (uint32_t)height;
    const uint32_t file_size = 14 + 40 + pixel_bytes;

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        ESP_LOGE(TAG, "open %s failed: errno=%d", path, errno);
        return ESP_FAIL;
    }

    uint8_t hdr[54];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B';
    hdr[1] = 'M';
    put_le32(hdr + 2, file_size);
    put_le32(hdr + 10, 54);
    put_le32(hdr + 14, 40);
    put_le32(hdr + 18, (uint32_t)width);
    put_le32(hdr + 22, (uint32_t)height);
    put_le16(hdr + 26, 1);
    put_le16(hdr + 28, 24);
    put_le32(hdr + 34, pixel_bytes);
    if (fwrite(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) {
        fclose(fp);
        remove(path);
        return ESP_FAIL;
    }

    uint8_t *row = (uint8_t *)calloc(1, (size_t)stride);
    if (!row) {
        fclose(fp);
        remove(path);
        return ESP_ERR_NO_MEM;
    }

    for (int y = height - 1; y >= 0; --y) {
        const uint16_t *src = pixels + (size_t)y * (size_t)width;
        for (int x = 0; x < width; ++x) {
            const uint16_t p = src[x];
            const int r = (p >> 11) & 0x1f;
            const int g = (p >> 5) & 0x3f;
            const int b = p & 0x1f;
            row[x * 3 + 0] = (uint8_t)((b * 255) / 31);
            row[x * 3 + 1] = (uint8_t)((g * 255) / 63);
            row[x * 3 + 2] = (uint8_t)((r * 255) / 31);
        }
        if (fwrite(row, 1, (size_t)stride, fp) != (size_t)stride) {
            free(row);
            fclose(fp);
            remove(path);
            return ESP_FAIL;
        }
    }
    free(row);
    fclose(fp);
    return ESP_OK;
}

esp_err_t media_capture_save(const camera_still_t *still, char *path_out, size_t path_out_len)
{
    if (!still || !still->data || still->len == 0) return ESP_ERR_INVALID_ARG;
    esp_err_t err = ensure_dcim();
    if (err != ESP_OK) return err;

    const int num = next_img_number();
    char path[96];
    const bool as_jpeg = still->is_jpeg;

    if (as_jpeg) {
        snprintf(path, sizeof(path), "%s/%s%04d.JPG", CAPTURE_DIR, CAPTURE_PREFIX, num);
        err = write_jpeg(path, still->data, still->len);
    } else {
        /* RGB565 still: width*height little-endian pixels in data. */
        if (still->width <= 0 || still->height <= 0) return ESP_ERR_INVALID_ARG;
        const size_t need = (size_t)still->width * (size_t)still->height * sizeof(uint16_t);
        if (still->len < need) {
            ESP_LOGE(TAG, "RGB565 still too small: %zu < %zu", still->len, need);
            return ESP_ERR_INVALID_SIZE;
        }
        snprintf(path, sizeof(path), "%s/%s%04d.BMP", CAPTURE_DIR, CAPTURE_PREFIX, num);
        err = write_bmp_rgb565(path, (const uint16_t *)still->data, still->width, still->height);
    }

    if (err != ESP_OK) return err;
    if (path_out && path_out_len > 0) {
        snprintf(path_out, path_out_len, "%s", path);
    }
    ESP_LOGI(TAG, "saved %s (%zu bytes, %s)", path, still->len, as_jpeg ? "jpeg" : "bmp");
    return ESP_OK;
}

int media_capture_count(void)
{
    DIR *dir = opendir(CAPTURE_DIR);
    if (!dir) return 0;
    int count = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (parse_img_number(entry->d_name) >= 0) ++count;
    }
    closedir(dir);
    return count;
}
