#include "media_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "font8x8_basic.h"
#include "media.h"

#define TITLE_BG (uint16_t)(((0x0C & 0xF8) << 8) | ((0x17 & 0xFC) << 3) | (0x29 >> 3))
#define TITLE_FG (uint16_t)(((0xF4 & 0xF8) << 8) | ((0xF6 & 0xFC) << 3) | (0xFF >> 3))

/* Public-domain Shinonome glyphs, read from the SD card. ASCII stays in firmware. */
#define JP_FONT_PATH "/sdcard/SYSTEM/FONT/JP16.BIN"
#define GBK_FONT_PATH "/sdcard/SYSTEM/FONT/GBK16.FON"
#define UNIGBK_FONT_PATH "/sdcard/SYSTEM/FONT/UNIGBK.BIN"

extern const uint8_t jp16_bin_start[] asm("_binary_jp16_bin_start");
extern const uint8_t jp16_bin_end[] asm("_binary_jp16_bin_end");

static uint8_t *jp_blob;
static const uint16_t *jp_sjis;
static const uint32_t *jp_codes;
static const uint8_t *jp_bits;
static uint32_t jp_count;
static uint32_t jp_sjis_count;
static uint16_t jp_trails;
static bool jp_ok;
static int64_t jp_fail_us;

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void jp_clear(void)
{
    if (jp_blob) heap_caps_free(jp_blob);
    jp_blob = NULL;
    jp_sjis = NULL;
    jp_codes = NULL;
    jp_bits = NULL;
    jp_count = jp_sjis_count = 0;
    jp_trails = 0;
    jp_ok = false;
}

static void jp_install(void)
{
    const size_t expect = (size_t)(jp16_bin_end - jp16_bin_start);
    if (expect < 18 || expect > 512 * 1024) return;
    FILE *fp = fopen(JP_FONT_PATH, "rb");
    if (fp) {
        long have = -1;
        if (fseek(fp, 0, SEEK_END) == 0) have = ftell(fp);
        fclose(fp);
        if (have == (long)expect) return;
    }
    fp = fopen(JP_FONT_PATH, "wb");
    if (!fp) {
        ESP_LOGW("box3_font", "JP16 not written");
        return;
    }
    size_t wrote = 0;
    while (wrote < expect) {
        size_t chunk = expect - wrote;
        if (chunk > 4096) chunk = 4096;
        size_t n = fwrite(jp16_bin_start + wrote, 1, chunk, fp);
        if (n != chunk) break;
        wrote += n;
    }
    fclose(fp);
    ESP_LOGI("box3_font", "JP16 wrote %u/%u", (unsigned)wrote, (unsigned)expect);
}

static void jp_init(void)
{
    if (jp_ok) return;
    int64_t now = esp_timer_get_time();
    if (jp_fail_us && now - jp_fail_us < 2000000) return;
    if (!media_sd_ready()) return;
    jp_install();
    FILE *fp = fopen(JP_FONT_PATH, "rb");
    if (!fp) {
        jp_fail_us = now;
        return;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        jp_fail_us = now;
        return;
    }
    long size = ftell(fp);
    if (size < 18 || size > 512 * 1024 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        jp_fail_us = now;
        return;
    }
    uint8_t *buf = heap_caps_malloc((size_t)size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf || fread(buf, 1, (size_t)size, fp) != (size_t)size) {
        if (buf) heap_caps_free(buf);
        fclose(fp);
        jp_fail_us = now;
        return;
    }
    fclose(fp);
    uint16_t trails = rd16(buf + 8);
    uint32_t sjis_count = rd32(buf + 10);
    uint32_t glyphs = rd32(buf + 14);
    size_t cursor = 18u + (size_t)sjis_count * 2u;
    cursor = (cursor + 3u) & ~3u;
    size_t need = cursor + (size_t)glyphs * 4u + (size_t)glyphs * 32u;
    if (memcmp(buf, "JP16", 4) != 0 || !trails || !glyphs || (size_t)size < need) {
        heap_caps_free(buf);
        jp_fail_us = now;
        return;
    }
    jp_clear();
    jp_blob = buf;
    jp_sjis = (const uint16_t *)(buf + 18);
    jp_trails = trails;
    jp_sjis_count = sjis_count;
    jp_codes = (const uint32_t *)(buf + cursor);
    jp_bits = buf + cursor + (size_t)glyphs * 4u;
    jp_count = glyphs;
    jp_ok = true;
    jp_fail_us = 0;
    ESP_LOGI("box3_font", "JP16 %u glyphs", (unsigned)jp_count);
}

static const uint8_t *jp_glyph(uint32_t code)
{
    jp_init();
    if (!jp_ok) return NULL;
    uint32_t lo = 0, hi = jp_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        uint32_t got = jp_codes[mid];
        if (got == code) return jp_bits + (size_t)mid * 32u;
        if (got < code) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

static int sjis_lead(uint8_t lead)
{
    if (lead >= 0x81 && lead <= 0x9F) return lead - 0x81;
    if (lead >= 0xE0 && lead <= 0xFC) return (lead - 0xE0) + 31;
    return -1;
}

static int sjis_trail(uint8_t trail)
{
    if (trail >= 0x40 && trail <= 0x7E) return trail - 0x40;
    if (trail >= 0x80 && trail <= 0xFC) return (trail - 0x80) + 63;
    return -1;
}

static uint32_t sjis_pair(uint8_t lead, uint8_t trail)
{
    jp_init();
    int li = sjis_lead(lead);
    int ti = sjis_trail(trail);
    if (!jp_ok || li < 0 || ti < 0) return 0;
    uint32_t index = (uint32_t)li * jp_trails + (uint32_t)ti;
    if (index >= jp_sjis_count) return 0;
    return jp_sjis[index];
}

static FILE *gbk_font;
static FILE *unicode_map;
/* Pairs in the Unicode -> GBK half of UNIGBK.BIN; 0 until the table opens. */
static long gbk_pairs;
/* What cached_text holds: the path is only non-empty when text, length and the
   UTF-8 flag all describe the same buffer, so a load that fails clears it and the
   next request reloads instead of trusting a stale trio. */
static char cached_path[256];
static uint8_t *cached_text;
static size_t cached_len;
static bool cached_utf8;
static int line_at[480];
static int line_count;
/* ensure_fonts() runs once per glyph, so a font that is not on the card has to be
   reported once instead of on every character. */
static bool gbk_missing_logged;
static bool unigbk_missing_logged;

static void put_pixel(uint16_t *dst, int width, int height, int x, int y, uint16_t color)
{
    if ((unsigned)x >= (unsigned)width || (unsigned)y >= (unsigned)height) return;
    dst[y * width + x] = color;
}

static void draw_ascii(uint16_t *dst, int width, int height, int x, int y, uint32_t code, uint16_t color, int scale)
{
    if (code > 127) code = '?';
    const unsigned char *glyph = font8x8_basic[code];
    for (int row = 0; row < 8; ++row) {
        unsigned char bits = glyph[row];
        for (int col = 0; col < 8; ++col) {
            if ((bits & (1U << col)) == 0) continue;
            for (int sy = 0; sy < scale; ++sy) {
                for (int sx = 0; sx < scale; ++sx) put_pixel(dst, width, height, x + col * scale + sx, y + row * scale + sy, color);
            }
        }
    }
}

static int gbk_offset(uint8_t high, uint8_t low)
{
    if (high < 0x81 || low < 0x40 || low == 0x7F || low == 0xFF) return -1;
    unsigned column = low < 0x7F ? (unsigned)(low - 0x40) : (unsigned)(low - 0x41);
    unsigned row = (unsigned)(high - 0x81);
    return (int)((190U * row + column) * 32U);
}

static void ensure_fonts(void)
{
    if (!gbk_font) {
        gbk_font = fopen(GBK_FONT_PATH, "rb");
        if (!gbk_font && !gbk_missing_logged) {
            gbk_missing_logged = true;
            ESP_LOGE("box3_font", "%s missing: every CJK glyph falls back to '?'", GBK_FONT_PATH);
        }
    }
    if (unicode_map) return;
    unicode_map = fopen(UNIGBK_FONT_PATH, "rb");
    if (!unicode_map) {
        if (!unigbk_missing_logged) {
            unigbk_missing_logged = true;
            ESP_LOGE("box3_font", "%s missing: no Unicode to GBK mapping, UTF-8 CJK falls back to '?'",
                     UNIGBK_FONT_PATH);
        }
        return;
    }
    /* UNIGBK.BIN is FatFS cc936.c's table dump: the first half maps Unicode to
       GBK as 4-byte {unicode, gbk} pairs sorted by Unicode, the second half is
       the reverse map. Only the forward half is used here, and it is exactly half
       the file, so size / 8 counts its records. */
    long size = -1;
    if (fseek(unicode_map, 0, SEEK_END) == 0) size = ftell(unicode_map);
    if (size < 8 || (size % 8) != 0) {
        fclose(unicode_map);
        unicode_map = NULL;
        return;
    }
    gbk_pairs = size / 8;
}

void text_files_close(void)
{
    if (gbk_font) fclose(gbk_font);
    if (unicode_map) fclose(unicode_map);
    gbk_font = unicode_map = NULL;
    gbk_pairs = 0;
    gbk_missing_logged = false;
    unigbk_missing_logged = false;
    jp_clear();
    jp_fail_us = 0;
    cached_path[0] = 0;
    if (cached_text) {
        free(cached_text);
        cached_text = NULL;
        cached_len = 0;
    }
}

/* The table only holds code points that have a mapping, so the entry for a code
   point cannot be found by indexing; binary search the sorted pairs instead. */
static bool unicode_to_gbk(uint32_t code, uint8_t *high, uint8_t *low)
{
    /* Every caller feeds the result straight to gbk_read(), so without the bitmap
       font the mapping is useless. Bailing out here also skips the ~13 random
       sector reads the search would otherwise spend per CJK glyph. */
    if (!unicode_map || !gbk_font || gbk_pairs <= 0 || code < 128 || code > 0xFFFF) return false;
    long lo = 0;
    long hi = gbk_pairs - 1;
    uint8_t entry[4];
    while (lo <= hi) {
        const long mid = lo + (hi - lo) / 2;
        if (fseek(unicode_map, mid * 4, SEEK_SET) != 0) return false;
        if (fread(entry, 1, 4, unicode_map) != 4) return false;
        const uint16_t uni = (uint16_t)(entry[0] | ((uint16_t)entry[1] << 8));
        if (uni == code) {
            const uint16_t gbk = (uint16_t)(entry[2] | ((uint16_t)entry[3] << 8));
            if (gbk < 0x8140) return false;
            *high = (uint8_t)(gbk >> 8);
            *low = (uint8_t)(gbk & 0xFF);
            return true;
        }
        if (uni < code) lo = mid + 1;
        else hi = mid - 1;
    }
    return false;
}

/* The unused half of UNIGBK.BIN: the same pairs written backwards, as 4-byte
   {gbk, unicode} records ascending by GBK code, so it binary searches like the
   forward table. Both the field order and the ordering were checked offline
   against every record of the forward half (see .artifacts/verify_unigbk_reverse.py).
   Unlike unicode_to_gbk() this one is worth doing without the bitmap font: the
   code point it returns can also be looked up in JP16. */
static bool gbk_to_unicode(uint8_t high, uint8_t low, uint32_t *code)
{
    const uint16_t want = (uint16_t)(((uint16_t)high << 8) | low);
    if (!unicode_map || gbk_pairs <= 0 || want < 0x8140) return false;
    long lo = 0;
    long hi = gbk_pairs - 1;
    uint8_t entry[4];
    while (lo <= hi) {
        const long mid = lo + (hi - lo) / 2;
        if (fseek(unicode_map, (long)gbk_pairs * 4 + mid * 4, SEEK_SET) != 0) return false;
        if (fread(entry, 1, 4, unicode_map) != 4) return false;
        const uint16_t gbk = (uint16_t)(entry[0] | ((uint16_t)entry[1] << 8));
        if (gbk == want) {
            *code = (uint16_t)(entry[2] | ((uint16_t)entry[3] << 8));
            return true;
        }
        if (gbk < want) lo = mid + 1;
        else hi = mid - 1;
    }
    return false;
}

static void draw_bits16(uint16_t *dst, int width, int height, int x, int y, const uint8_t *glyph, uint16_t color)
{
    for (int row = 0; row < 16; ++row) {
        uint16_t bits = (uint16_t)((glyph[row * 2] << 8) | glyph[row * 2 + 1]);
        for (int col = 0; col < 16; ++col) {
            if (bits & (0x8000U >> col)) put_pixel(dst, width, height, x + col, y + row, color);
        }
    }
}

static bool draw_jp(uint16_t *dst, int width, int height, int x, int y, uint32_t code, uint16_t color)
{
    const uint8_t *glyph = jp_glyph(code);
    if (!glyph) return false;
    draw_bits16(dst, width, height, x, y, glyph, color);
    return true;
}

static bool gbk_read(uint8_t high, uint8_t low, uint8_t *glyph)
{
    int offset = gbk_offset(high, low);
    if (offset < 0 || !gbk_font) return false;
    if (fseek(gbk_font, offset, SEEK_SET) != 0) return false;
    return fread(glyph, 1, 32, gbk_font) == 32;
}

static bool draw_gbk(uint16_t *dst, int width, int height, int x, int y, uint8_t high, uint8_t low, uint16_t color)
{
    uint8_t glyph[32];
    if (!gbk_read(high, low, glyph)) return false;
    draw_bits16(dst, width, height, x, y, glyph, color);
    return true;
}

/* JP16 carries the fullwidth voiced marks but not the halfwidth ones, so
   halfwidth katakana with ﾞ or ﾟ would otherwise fall through to '?'. */
static uint32_t jp_alias(uint32_t code)
{
    if (code == 0xFF9E) return 0x309B;
    if (code == 0xFF9F) return 0x309C;
    return code;
}

static int glyph_width(uint32_t code)
{
    return code < 128 ? 8 : 16;
}

static void draw_code(uint16_t *dst, int width, int height, int x, int y, uint32_t code, uint16_t color, bool utf8)
{
    if (code < 128) {
        draw_ascii(dst, width, height, x, y, code, color, 1);
        return;
    }
    if (code == 0xFEFF) return;
    ensure_fonts();
    uint8_t high = 0, low = 0;
    if (utf8 && unicode_to_gbk(code, &high, &low) && draw_gbk(dst, width, height, x, y, high, low, color)) return;
    if (!utf8 && code <= 0xFFFF && draw_gbk(dst, width, height, x, y, (uint8_t)(code >> 8), (uint8_t)code, color)) return;
    if (draw_jp(dst, width, height, x, y, jp_alias(code), color)) return;
    draw_ascii(dst, width, height, x, y, '?', color, 1);
}

static bool decode_utf8(const uint8_t **cursor, const uint8_t *end, uint32_t *code)
{
    if (*cursor >= end) return false;
    const uint8_t *p = *cursor;
    uint8_t lead = *p;
    if (lead < 0x80) {
        *code = lead;
        *cursor = p + 1;
        return true;
    }
    int need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 0;
    if (!need || p + need > end) return false;
    uint32_t value = lead & (need == 2 ? 0x1F : need == 3 ? 0x0F : 0x07);
    for (int i = 1; i < need; ++i) {
        if ((p[i] & 0xC0) != 0x80) return false;
        value = (value << 6) | (p[i] & 0x3F);
    }
    *code = value;
    *cursor = p + need;
    return true;
}

static bool text_is_utf8(const uint8_t *data, size_t length)
{
    const uint8_t *p = data;
    const uint8_t *end = data + length;
    bool high = false;
    while (p < end) {
        uint32_t code = 0;
        const uint8_t *before = p;
        if (!decode_utf8(&p, end, &code)) return false;
        if (p == before) return false;
        if (code >= 128) high = true;
    }
    (void)high;
    return true;
}

static int wrap_lines(const uint8_t *data, size_t length, int pixel_width, bool utf8)
{
    line_count = 0;
    line_at[line_count++] = 0;
    int x = 0;
    size_t index = 0;
    while (index < length && line_count < (int)(sizeof(line_at) / sizeof(line_at[0]))) {
        if (data[index] == '\n') {
            x = 0;
            index++;
            line_at[line_count++] = (int)index;
            continue;
        }
        if (data[index] == '\r') {
            index++;
            continue;
        }
        uint32_t code = data[index];
        int advance = 1;
        int width = 8;
        if (utf8) {
            const uint8_t *cursor = data + index;
            const uint8_t *start = cursor;
            if (!decode_utf8(&cursor, data + length, &code)) break;
            advance = (int)(cursor - start);
            if (code == 0xFEFF) {
                index += (size_t)advance;
                continue;
            }
            width = glyph_width(code);
        } else if (data[index] >= 0x81 && index + 1 < length) {
            code = ((uint32_t)data[index] << 8) | data[index + 1];
            advance = 2;
            width = 16;
        }
        if (x > 0 && x + width > pixel_width) {
            x = 0;
            line_at[line_count++] = (int)index;
            continue;
        }
        x += width;
        index += (size_t)advance;
    }
    return line_count;
}

static void draw_range(uint16_t *dst, int width, int height, const uint8_t *data, size_t length, int start, int stop,
                       bool utf8)
{
    int x = 0;
    int y = 0;
    size_t index = (size_t)start;
    size_t end = (size_t)stop;
    while (index < end && y + 16 <= height) {
        if (data[index] == '\n') {
            y += 16;
            x = 0;
            index++;
            continue;
        }
        if (data[index] == '\r') {
            index++;
            continue;
        }
        uint32_t code = data[index];
        int advance = 1;
        int glyph = 8;
        bool pair = false;
        if (utf8) {
            const uint8_t *cursor = data + index;
            const uint8_t *from = cursor;
            if (!decode_utf8(&cursor, data + end, &code)) break;
            advance = (int)(cursor - from);
            if (code == 0xFEFF) {
                index += (size_t)advance;
                continue;
            }
            glyph = glyph_width(code);
        } else if (data[index] >= 0x81 && index + 1 < end) {
            code = ((uint32_t)data[index] << 8) | data[index + 1];
            advance = 2;
            glyph = 16;
            pair = true;
        }
        if (x > 0 && x + glyph > width) {
            y += 16;
            x = 0;
        }
        if (y + 16 > height) break;
        if (pair) {
            ensure_fonts();
            if (!draw_gbk(dst, width, height, x, y, (uint8_t)(code >> 8), (uint8_t)code, TITLE_FG)) {
                draw_ascii(dst, width, height, x, y, '?', TITLE_FG, 1);
            }
        }
        else draw_code(dst, width, height, x, y, code, TITLE_FG, utf8);
        x += glyph;
        index += (size_t)advance;
    }
}

/* Longest normalised title: a name is at most 239 bytes of the catalog path, and
   two raw bytes can widen to three UTF-8 bytes. */
#define TITLE_TEXT_MAX 384

/* Titles are FAT names, i.e. whatever bytes the writer used: UTF-8, GBK or
   Shift-JIS. The loops below only understand Unicode code points, so they read a
   normalised copy made by title_stream() and step it with title_next(); when no
   mapping table is available the raw bytes are walked as GBK pairs, the fallback
   the body text already uses. Defined past promote_sjis(), whose helpers they
   borrow. */
static bool title_next(const uint8_t **cursor, const uint8_t *end, uint32_t *code, bool utf8);
static void title_stream(const char *raw, uint8_t *scratch, size_t cap, const uint8_t **cursor, const uint8_t **end,
                         bool *is_utf8);

void text_draw_title(uint16_t *dst, int width, int height, const char *utf8)
{
    if (!dst || width < 8 || height < 8) return;
    for (int i = 0; i < width * height; ++i) dst[i] = TITLE_BG;
    if (!utf8 || !utf8[0]) return;
    uint8_t scratch[TITLE_TEXT_MAX];
    const uint8_t *cursor = NULL;
    const uint8_t *end = NULL;
    bool is_utf8 = true;
    title_stream(utf8, scratch, sizeof(scratch), &cursor, &end, &is_utf8);
    int x = 0;
    while (cursor < end && x + 8 <= width) {
        uint32_t code = 0;
        if (!title_next(&cursor, end, &code, is_utf8)) break;
        if (code == 0xFEFF) continue;
        int glyph = 16;
        if (x + glyph > width) break;
        if (code < 128) draw_ascii(dst, width, height, x, 0, code, TITLE_FG, 2);
        else {
            ensure_fonts();
            uint8_t high = 0, low = 0;
            bool drawn = false;
            if (is_utf8) drawn = unicode_to_gbk(code, &high, &low) && draw_gbk(dst, width, height, x, 0, high, low, TITLE_FG);
            else if (code <= 0xFFFF) drawn = draw_gbk(dst, width, height, x, 0, (uint8_t)(code >> 8), (uint8_t)code, TITLE_FG);
            /* Only a real code point may be looked up in JP16: an unmapped byte
               pair is an offset into the GBK bitmap, not a character. */
            if (!drawn && is_utf8) drawn = draw_jp(dst, width, height, x, 0, jp_alias(code), TITLE_FG);
            if (!drawn) draw_ascii(dst, width, height, x, 0, '?', TITLE_FG, 2);
        }
        x += glyph;
    }
}

/* Glyph cells the title may be drawn at, largest first. CJK only exists at 16x16
   on this card, so anything smaller is a nearest-neighbour reduction of the same
   bitmap; 16 and 12 stay legible, 8 is the last resort for a very long name. */
static const int title_sizes[] = {16, 12, 8};
#define TITLE_SIZE_COUNT ((int)(sizeof(title_sizes) / sizeof(title_sizes[0])))

static void draw_ascii_scaled(uint16_t *dst, int width, int height, int x, int y, uint32_t code, uint16_t color,
                              int size)
{
    if (code > 127) code = '?';
    const unsigned char *glyph = font8x8_basic[code];
    for (int row = 0; row < size; ++row) {
        unsigned char bits = glyph[row * 8 / size];
        for (int col = 0; col < size; ++col) {
            if (bits & (1U << (col * 8 / size))) put_pixel(dst, width, height, x + col, y + row, color);
        }
    }
}

static void draw_bits16_scaled(uint16_t *dst, int width, int height, int x, int y, const uint8_t *glyph,
                               uint16_t color, int size)
{
    for (int row = 0; row < size; ++row) {
        int sy = row * 16 / size;
        uint16_t bits = (uint16_t)((glyph[sy * 2] << 8) | glyph[sy * 2 + 1]);
        for (int col = 0; col < size; ++col) {
            if (bits & (0x8000U >> (col * 16 / size))) put_pixel(dst, width, height, x + col, y + row, color);
        }
    }
}

static void draw_code_scaled(uint16_t *dst, int width, int height, int x, int y, uint32_t code, uint16_t color,
                             int size, bool utf8)
{
    if (code < 128) {
        draw_ascii_scaled(dst, width, height, x, y, code, color, size);
        return;
    }
    ensure_fonts();
    uint8_t high = 0, low = 0;
    uint8_t glyph[32];
    if (utf8) {
        if (unicode_to_gbk(code, &high, &low) && gbk_read(high, low, glyph)) {
            draw_bits16_scaled(dst, width, height, x, y, glyph, color, size);
            return;
        }
    } else if (code <= 0xFFFF && gbk_read((uint8_t)(code >> 8), (uint8_t)code, glyph)) {
        /* Unmapped byte pair: an index into the GBK bitmap rather than a character. */
        draw_bits16_scaled(dst, width, height, x, y, glyph, color, size);
        return;
    } else {
        draw_ascii_scaled(dst, width, height, x, y, '?', color, size);
        return;
    }
    const uint8_t *jp = jp_glyph(jp_alias(code));
    if (jp) {
        draw_bits16_scaled(dst, width, height, x, y, jp, color, size);
        return;
    }
    draw_ascii_scaled(dst, width, height, x, y, '?', color, size);
}

/* Lines the title occupies at `size`, or 0 when a single glyph cannot fit. Counts
   the same code point stream the drawing walks, so the wrap cannot drift. */
static int title_line_count(const char *utf8, int width, int size)
{
    if (width < size) return 0;
    uint8_t scratch[TITLE_TEXT_MAX];
    const uint8_t *cursor = NULL;
    const uint8_t *end = NULL;
    bool is_utf8 = true;
    title_stream(utf8, scratch, sizeof(scratch), &cursor, &end, &is_utf8);
    int lines = 1;
    int x = 0;
    while (cursor < end) {
        uint32_t code = 0;
        if (!title_next(&cursor, end, &code, is_utf8)) break;
        if (code == 0xFEFF) continue;
        if (x + size > width) {
            ++lines;
            x = 0;
        }
        x += size;
    }
    return lines;
}

int text_render_title_block(uint16_t *dst, int width, int max_height, const char *utf8)
{
    if (!dst || width < 8 || max_height < 8) return 0;
    for (int i = 0; i < width * max_height; ++i) dst[i] = TITLE_BG;
    if (!utf8 || !utf8[0]) return 0;

    /* Largest cell whose wrapped line count still fits the height, so short names
       stay at full size and only long ones shrink. */
    int size = 0;
    for (int i = 0; i < TITLE_SIZE_COUNT; ++i) {
        int lines = title_line_count(utf8, width, title_sizes[i]);
        if (lines > 0 && lines * title_sizes[i] <= max_height) {
            size = title_sizes[i];
            break;
        }
    }
    if (!size) {
        /* Even the smallest cell overflows: draw what fits and drop the rest. */
        size = title_sizes[TITLE_SIZE_COUNT - 1];
        if (max_height < size) return 0;
    }

    uint8_t scratch[TITLE_TEXT_MAX];
    const uint8_t *cursor = NULL;
    const uint8_t *end = NULL;
    bool is_utf8 = true;
    title_stream(utf8, scratch, sizeof(scratch), &cursor, &end, &is_utf8);

    int x = 0;
    int y = 0;
    while (cursor < end) {
        uint32_t code = 0;
        if (!title_next(&cursor, end, &code, is_utf8)) break;
        if (code == 0xFEFF) continue;
        if (x + size > width) {
            x = 0;
            y += size;
        }
        if (y + size > max_height) break;
        draw_code_scaled(dst, width, max_height, x, y, code, TITLE_FG, size, is_utf8);
        x += size;
    }
    return y + size <= max_height ? y + size : max_height;
}

static bool valid_sjis(const uint8_t *data, size_t length, int *kana_pairs)
{
    *kana_pairs = 0;
    size_t i = 0;
    while (i < length) {
        uint8_t lead = data[i];
        if (lead < 0x80) {
            i++;
            continue;
        }
        if (lead >= 0xA1 && lead <= 0xDF) {
            i++;
            continue;
        }
        if (sjis_lead(lead) < 0 || i + 1 >= length) return false;
        uint32_t code = sjis_pair(lead, data[i + 1]);
        if (!code) return false;
        if (code >= 0x3040 && code <= 0x30FF) (*kana_pairs)++;
        i += 2;
    }
    return true;
}

/* GBK text uses lead bytes that Shift-JIS keeps for single-byte kana or does not use. */
static bool has_gbk_only_lead(const uint8_t *data, size_t length)
{
    size_t i = 0;
    while (i < length) {
        uint8_t lead = data[i];
        if (lead < 0x81) {
            i++;
            continue;
        }
        if (i + 1 >= length) return false;
        uint8_t trail = data[i + 1];
        if (trail < 0x40 || trail == 0x7F || trail > 0xFE) return false;
        if (lead == 0xA0 || lead >= 0xFD || (lead >= 0xA1 && lead <= 0xDF)) return true;
        i += 2;
    }
    return false;
}

static bool prefer_sjis(const uint8_t *data, size_t length)
{
    int kana = 0;
    bool high = false;
    for (size_t i = 0; i < length; ++i) {
        if (data[i] >= 0x80) high = true;
    }
    if (!high || !valid_sjis(data, length, &kana)) return false;
    if (kana > 0) return true;
    return !has_gbk_only_lead(data, length);
}

static void utf8_put(uint8_t *out, size_t *used, size_t cap, uint32_t code)
{
    if (code < 0x80) {
        if (*used < cap) out[(*used)++] = (uint8_t)code;
    } else if (code < 0x800) {
        if (*used + 1 < cap) {
            out[(*used)++] = (uint8_t)(0xC0 | (code >> 6));
            out[(*used)++] = (uint8_t)(0x80 | (code & 0x3F));
        }
    } else if (*used + 2 < cap) {
        out[(*used)++] = (uint8_t)(0xE0 | (code >> 12));
        out[(*used)++] = (uint8_t)(0x80 | ((code >> 6) & 0x3F));
        out[(*used)++] = (uint8_t)(0x80 | (code & 0x3F));
    }
}

static void promote_sjis(void)
{
    if (!cached_text || !cached_len || !prefer_sjis(cached_text, cached_len)) return;
    size_t cap = cached_len * 3 + 1;
    uint8_t *out = malloc(cap);
    if (!out) return;
    size_t used = 0;
    size_t i = 0;
    while (i < cached_len && used + 3 < cap) {
        uint8_t lead = cached_text[i];
        if (lead < 0x80) {
            out[used++] = lead;
            i++;
            continue;
        }
        uint32_t code;
        if (lead >= 0xA1 && lead <= 0xDF) {
            code = 0xFF61u + (uint32_t)(lead - 0xA1);
            i++;
        } else if (i + 1 < cached_len) {
            code = sjis_pair(lead, cached_text[i + 1]);
            i += 2;
        } else {
            break;
        }
        if (!code) code = '?';
        utf8_put(out, &used, cap, code);
    }
    free(cached_text);
    cached_text = out;
    cached_len = used;
    cached_utf8 = true;
}

/* Turn a file name into the code point stream the title loops walk. Plain UTF-8 is
   copied as it is; Shift-JIS and GBK are mapped to Unicode with the same helpers
   the body text uses, and a byte that maps to nothing becomes '?' instead of
   ending the loop the way a failed decode_utf8() used to. Returns false when GBK
   cannot be mapped at all, leaving the caller to read the raw bytes. */
static bool title_normalise(const char *raw, uint8_t *out, size_t cap, size_t *length, bool *is_utf8)
{
    *length = 0;
    *is_utf8 = true;
    const uint8_t *data = (const uint8_t *)raw;
    const size_t len = strlen(raw);
    if (!len) return true;
    if (text_is_utf8(data, len)) {
        const size_t copy = len < cap ? len : cap;
        memcpy(out, data, copy);
        *length = copy;
        return true;
    }
    ensure_fonts();
    /* Without the reverse table nothing here can be mapped, but the bytes may
       still draw as raw GBK pairs, which is the caller's call to make. */
    const bool sjis = prefer_sjis(data, len);
    if (!sjis && (!unicode_map || gbk_pairs <= 0)) return false;
    size_t used = 0;
    size_t i = 0;
    while (i < len && used + 4 <= cap) {
        uint8_t lead = data[i];
        uint32_t code = 0;
        if (lead < 0x80) {
            code = lead;
            i++;
        } else if (sjis && lead >= 0xA1 && lead <= 0xDF) {
            code = 0xFF61u + (uint32_t)(lead - 0xA1);
            i++;
        } else if (i + 1 < len) {
            code = sjis ? sjis_pair(lead, data[i + 1]) : 0;
            if (!sjis) gbk_to_unicode(lead, data[i + 1], &code);
            i += 2;
        } else {
            break; /* Lone high byte at the end. */
        }
        if (!code) code = '?';
        utf8_put(out, &used, cap, code);
    }
    *length = used;
    return used > 0;
}

/* The code point sequence to walk: the normalised copy when there is one,
   otherwise the original bytes read as GBK pairs. */
static void title_stream(const char *raw, uint8_t *scratch, size_t cap, const uint8_t **cursor, const uint8_t **end,
                         bool *is_utf8)
{
    size_t length = 0;
    if (title_normalise(raw, scratch, cap, &length, is_utf8)) {
        *cursor = scratch;
        *end = scratch + length;
        return;
    }
    *cursor = (const uint8_t *)raw;
    *end = *cursor + strlen(raw);
    *is_utf8 = false;
}

/* One title cell: a code point when the stream is UTF-8, otherwise a GBK byte pair
   read the same way draw_range() reads body text. */
static bool title_next(const uint8_t **cursor, const uint8_t *end, uint32_t *code, bool utf8)
{
    if (*cursor >= end) return false;
    if (utf8) return decode_utf8(cursor, end, code);
    /* Reading the raw bytes only happens without the mapping table, and every plain
       byte is still its own ASCII character there: only the high ones pair up, so a
       name keeps its digits and extension instead of turning them into placeholders. */
    if (**cursor < 0x80) {
        *code = **cursor;
        *cursor += 1;
    } else if (**cursor >= 0x81 && *cursor + 1 < end) {
        *code = ((uint32_t)(*cursor)[0] << 8) | (*cursor)[1];
        *cursor += 2;
    } else {
        /* Stray high byte with no partner: one placeholder cell so a truncated
           name still draws to its end instead of stopping mid-title. */
        *code = '?';
        *cursor += 1;
    }
    return true;
}

bool text_render_file(const char *path, int page, uint16_t *dst, int box_w, int box_h, int *pages, char *info, size_t info_len)
{
    if (!path || !dst || box_w < 16 || box_h < 16) return false;
    if (strcmp(cached_path, path) != 0) {
        FILE *fp = fopen(path, "rb");
        if (!fp) {
            /* Not loaded, so drop the record of what is buffered: caching cannot be
               assumed to still match after any failed load. */
            cached_path[0] = 0;
            snprintf(info, info_len, "Cannot open");
            return false;
        }
        /* Fill a fresh buffer before freeing the old one, so a failed allocation
           leaves the previous text usable instead of a NULL the next request for
           that same path would dereference. */
        uint8_t *fresh = malloc(16 * 1024);
        size_t fresh_len = fresh ? fread(fresh, 1, 16 * 1024, fp) : 0;
        fclose(fp);
        if (!fresh) {
            cached_path[0] = 0;
            return false;
        }
        if (cached_text) free(cached_text);
        cached_text = fresh;
        cached_len = fresh_len;
        cached_utf8 = text_is_utf8(cached_text, cached_len);
        if (!cached_utf8) promote_sjis();
        snprintf(cached_path, sizeof(cached_path), "%s", path);
        ensure_fonts();
    }
    int rows = box_h / 16;
    if (rows < 1) rows = 1;
    wrap_lines(cached_text, cached_len, box_w, cached_utf8);
    int page_count = (line_count + rows - 1) / rows;
    if (page_count < 1) page_count = 1;
    if (page < 0) page = 0;
    if (page >= page_count) page = page_count - 1;
    for (int i = 0; i < box_w * box_h; ++i) dst[i] = TITLE_BG;
    int first = page * rows;
    int start = first < line_count ? line_at[first] : 0;
    int stop = (first + rows) < line_count ? line_at[first + rows] : (int)cached_len;
    draw_range(dst, box_w, box_h, cached_text, cached_len, start, stop, cached_utf8);
    if (pages) *pages = page_count;
    snprintf(info, info_len, "Text %d/%d", page + 1, page_count);
    return true;
}
