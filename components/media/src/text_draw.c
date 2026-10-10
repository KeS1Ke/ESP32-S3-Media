#include "media_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "font8x8_basic.h"
#include "title_font8x16.h"
#include "media.h"

#define TITLE_BG (uint16_t)(((0x0C & 0xF8) << 8) | ((0x17 & 0xFC) << 3) | (0x29 >> 3))
#define TITLE_FG (uint16_t)(((0xF4 & 0xF8) << 8) | ((0xF6 & 0xFC) << 3) | (0xFF >> 3))
/* Audio marquee ink only. Distinct from TITLE_BG so the UI can mask it.
   Gallery and body text keep TITLE_FG. */
#define TITLE_AUDIO_INK ((uint16_t)0)

/* Gallery/body Shinonome glyphs are read from the SD card; jp_init() must never
   create or overwrite the file. Audio uses the verified embedded copy below.
   Missing or malformed card fonts are retried after a 2 s backoff. */
#define JP_FONT_PATH "/sdcard/SYSTEM/FONT/JP16.BIN"
#define GBK_FONT_PATH "/sdcard/SYSTEM/FONT/GBK16.FON"
#define UNIGBK_FONT_PATH "/sdcard/SYSTEM/FONT/UNIGBK.BIN"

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

static void jp_init(void)
{
    if (jp_ok) return;
    int64_t now = esp_timer_get_time();
    if (jp_fail_us && now - jp_fail_us < 2000000) return;
    if (!media_sd_ready()) return;
    FILE *fp = fopen(JP_FONT_PATH, "rb");
    if (!fp) {
        /* Re-stamp on every failure: the backoff starts when the card was last
           seen without the font, not when this attempt began. */
        jp_fail_us = esp_timer_get_time();
        return;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        jp_fail_us = esp_timer_get_time();
        return;
    }
    long size = ftell(fp);
    if (size < 18 || size > 512 * 1024 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        jp_fail_us = esp_timer_get_time();
        return;
    }
    uint8_t *buf = heap_caps_malloc((size_t)size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf || fread(buf, 1, (size_t)size, fp) != (size_t)size) {
        if (buf) heap_caps_free(buf);
        fclose(fp);
        jp_fail_us = esp_timer_get_time();
        return;
    }
    fclose(fp);
    uint16_t trails = rd16(buf + 8);
    uint32_t sjis_count = rd32(buf + 10);
    uint32_t glyphs = rd32(buf + 14);
    /* Check every header field before any product. A wrapped `need` would pass a
       plain total-size test while the counts still point jp_sjis[]/jp_codes[] far
       past the blob. Bounds: the 18-byte header; one sjis entry per 2 bytes left;
       60 lead values x 188 trail values for the pair table; 1..188 trail columns
       for the sjis_pair() row stride; glyphs against the bytes actually left. */
    size_t cursor = 0;
    bool header_ok = memcmp(buf, "JP16", 4) == 0 && size >= 18 &&
                     sjis_count <= ((size_t)size - 18u) / 2u &&
                     sjis_count <= 60u * 188u &&
                     trails >= 1u && trails <= 188u;
    if (header_ok) {
        cursor = (18u + (size_t)sjis_count * 2u + 3u) & ~(size_t)3u;
        /* cursor + glyphs * 36 <= size follows from this division, so the layout
           math below cannot wrap and need not be recomputed. */
        header_ok = cursor <= (size_t)size && glyphs >= 1u && glyphs <= ((size_t)size - cursor) / 36u;
    }
    if (!header_ok) {
        heap_caps_free(buf);
        /* Re-read the clock instead of reusing `now`: the full-file read above
           takes time, and a stamp from the entry would already look expired. */
        jp_fail_us = esp_timer_get_time();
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
   reported once instead of on every character, and a failed fopen() must not be
   retried for every glyph either: remember when it failed and retry after 2 s. */
static bool gbk_missing_logged;
static bool unigbk_missing_logged;
static int64_t gbk_fail_us;
static int64_t unigbk_fail_us;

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

/* Audio titles only. 16 rows, bit 7 = left. Body text stays on draw_ascii. */
static void draw_ascii8x16(uint16_t *dst, int width, int height, int x, int y, const uint8_t *glyph, uint16_t color)
{
    for (int row = 0; row < 16; ++row) {
        uint8_t bits = glyph[row];
        for (int col = 0; col < 8; ++col) {
            if (bits & (uint8_t)(0x80u >> col)) put_pixel(dst, width, height, x + col, y + row, color);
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
    /* The fonts live on the card. Without this guard the boot "No SD card" title
       (prepared before the mount), and anything else that runs first, would try
       to fopen() them, log "missing", and start the 2 s backoff -- which then
       covers the first real CJK track and can cache fallback glyphs. jp_init()
       already bails out the same way. */
    if (!media_sd_ready()) return;
    const int64_t now = esp_timer_get_time();
    if (!gbk_font && (!gbk_fail_us || now - gbk_fail_us >= 2000000)) {
        gbk_font = fopen(GBK_FONT_PATH, "rb");
        if (gbk_font) {
            gbk_fail_us = 0;
        } else {
            gbk_fail_us = now;
            if (!gbk_missing_logged) {
                gbk_missing_logged = true;
                ESP_LOGE("box3_font", "%s missing: every CJK glyph falls back to '?'", GBK_FONT_PATH);
            }
        }
    }
    if (unicode_map) return;
    if (unigbk_fail_us && now - unigbk_fail_us < 2000000) return;
    unicode_map = fopen(UNIGBK_FONT_PATH, "rb");
    if (!unicode_map) {
        unigbk_fail_us = now;
        if (!unigbk_missing_logged) {
            unigbk_missing_logged = true;
            ESP_LOGE("box3_font", "%s missing: no Unicode to GBK mapping, UTF-8 CJK falls back to '?'",
                     UNIGBK_FONT_PATH);
        }
        return;
    }
    unigbk_fail_us = 0;
    /* UNIGBK.BIN is FatFS cc936.c's table dump: the first half maps Unicode to
       GBK as 4-byte {unicode, gbk} pairs sorted by Unicode, the second half is
       the reverse map. Only the forward half is used here, and it is exactly half
       the file, so size / 8 counts its records. */
    long size = -1;
    if (fseek(unicode_map, 0, SEEK_END) == 0) size = ftell(unicode_map);
    if (size < 8 || (size % 8) != 0) {
        fclose(unicode_map);
        unicode_map = NULL;
        /* Malformed forever, so rate-limit reopening it like a missing file. */
        unigbk_fail_us = now;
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
    gbk_fail_us = 0;
    unigbk_fail_us = 0;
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
   against every record of the forward half (see .artifacts/scripts/verify_unigbk_reverse.py).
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

/* Body-text advance: ASCII is upscaled by draw_ascii(..., scale 2) in
   draw_code(), CJK and the '?' fallback are native 16x16. Half-width katakana
   (U+FF61–U+FF9F) is 8 px wide — JP16 stores them left-aligned in a 16x16 cell
   (see docs/媒体.md). */
static int glyph_width(uint32_t code)
{
    if (code >= 0xFF61u && code <= 0xFF9Fu) return 8;
    return 16;
}

static void draw_code(uint16_t *dst, int width, int height, int x, int y, uint32_t code, uint16_t color, bool utf8)
{
    if (code < 128) {
        /* 2x8x8: an 8x8 ASCII cell next to native 16x16 kanji looked half height,
           which read as "wrong font". */
        draw_ascii(dst, width, height, x, y, code, color, 2);
        return;
    }
    if (code == 0xFEFF) return;
    ensure_fonts();
    uint8_t high = 0, low = 0;
    if (utf8 && unicode_to_gbk(code, &high, &low) && draw_gbk(dst, width, height, x, y, high, low, color)) return;
    if (!utf8 && code <= 0xFFFF && draw_gbk(dst, width, height, x, y, (uint8_t)(code >> 8), (uint8_t)code, color)) return;
    if (draw_jp(dst, width, height, x, y, jp_alias(code), color)) return;
    draw_ascii(dst, width, height, x, y, '?', color, 2);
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

/* The body text is loaded with a single fread(16 KB), so a longer file can end in
   the middle of a multi-byte character. This reports only that one case: `lead`
   starts a sequence that runs past `end` and every byte actually present is a
   valid continuation. A completed sequence with a bad continuation byte, or a
   byte that can never start a sequence, is not forgiven. */
static bool utf8_truncated_tail(const uint8_t *lead, const uint8_t *end)
{
    if (lead >= end) return false;
    const uint8_t first = *lead;
    const int need = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : 2;
    if (first < 0xC2 || first > 0xF4) return false; /* Never a UTF-8 start byte. */
    if ((size_t)(end - lead) >= (size_t)need) return false; /* Complete by length: not truncated. */
    for (const uint8_t *q = lead + 1; q < end; ++q) {
        if ((*q & 0xC0) != 0x80) return false;
    }
    return true;
}

static bool text_is_utf8(const uint8_t *data, size_t length)
{
    const uint8_t *p = data;
    const uint8_t *end = data + length;
    while (p < end) {
        uint32_t code = 0;
        const uint8_t *before = p;
        if (!decode_utf8(&p, end, &code)) {
            /* A tail cut mid-character means the buffer was truncated, not that
               the file is GBK; without this the whole 16 KB window would be
               interpreted with the GBK paths and turn into garbage. Any other
               decode failure still rejects the file as non-UTF-8. */
            return utf8_truncated_tail(before, end);
        }
    }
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
        /* ASCII advances 16 px like every other cell, matching the 16x16 draw. */
        int width = 16;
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
        /* ASCII is drawn as a 16x16 cell by draw_code(), so its advance is 16. */
        int glyph = 16;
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
                draw_ascii(dst, width, height, x, y, '?', TITLE_FG, 2);
            }
        }
        else draw_code(dst, width, height, x, y, code, TITLE_FG, utf8);
        x += glyph;
        index += (size_t)advance;
    }
}

/* Longest normalised title: a FAT long name is at most 239 bytes, and every raw
   byte can widen to three UTF-8 bytes (a halfwidth SJIS kana is one byte that
   maps to a three-byte code point), so 239 * 3 + 1 covers the terminator. */
#define TITLE_TEXT_MAX (239 * 3 + 1)

/* Entry-point clamps mirroring media.c's buffers, which are not exported through
   media_internal.h: TITLE_MAX_W (MEDIA_MAX_W) for both title renderers and
   TITLE_VIEW_H (16) for the Gallery title strip, which is also the one cell
   height the scrolling Audio line draws at. The callers clamp already, but the
   renderers fill width * height pixels of caller-owned memory and must not depend
   on that. */
#define TITLE_MAX_W MEDIA_MAX_W
#define TITLE_VIEW_H 16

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
    if (width > TITLE_MAX_W) width = TITLE_MAX_W;
    if (height > TITLE_VIEW_H) height = TITLE_VIEW_H;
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

/* ---------------------------------------------------------------------------
   Scrolling title line.

   A name is measured and pre-decoded into one cell per code point, then drawn a
   viewport at a time at a horizontal offset. Two properties matter: the marquee
   never allocates a strip as wide as the name -- only the caller's viewport
   buffer -- and a repaint reads no glyph from the card, because every cell was
   resolved when the name was prepared. Preparation happens once per name change
   on the media task; it replaces the old "wrap and shrink the whole name on every
   retune" renderer, which is why no shrink factors exist here any more.

   The cell table is bounded by TITLE_CELL_MAX. A FAT long name is at most 239
   bytes, and the widest normalisation of one byte is a single cell (the SJIS
   halfwidth kana path), so a real name can never reach the cap; it only keeps a
   pathological stream from growing the allocation without bound.
   --------------------------------------------------------------------------- */
#define TITLE_CELL_MAX 256

enum { TITLE_CELL_ASCII, TITLE_CELL_BITS };

typedef struct {
    /* Code point, or the raw GBK pair when the stream is not UTF-8. */
    uint32_t code;
    /* 8 px for Latin and for halfwidth kana whose ink fits; 16 px otherwise. */
    uint16_t advance;
    uint8_t kind;
    /* ASCII stores 16 row bytes of the 8x16 font (bit 7 = left). BITS stores the
       16x16 row-major MSB-left bitmap. A repaint reads only this cache. */
    uint8_t bits[32];
} title_cell_t;

struct title_line {
    bool utf8;
    int count;
    int width;
    title_cell_t cells[];
};

/* Card GBK16 is column-major: two bytes per column, top pixel in the MSB.
   Audio titles store the same row-major MSB-left bitmap draw_bits16 already
   uses. Gallery draw_gbk() is unchanged. */
static void gbk_columns_to_rows(const uint8_t *src, uint8_t *dst)
{
    memset(dst, 0, 32);
    for (int col = 0; col < 16; ++col) {
        uint8_t top = src[col * 2];
        uint8_t bot = src[col * 2 + 1];
        for (int i = 0; i < 8; ++i) {
            if (top & (uint8_t)(0x80u >> i)) dst[i * 2 + (col >> 3)] |= (uint8_t)(0x80u >> (col & 7));
            if (bot & (uint8_t)(0x80u >> i)) dst[(i + 8) * 2 + (col >> 3)] |= (uint8_t)(0x80u >> (col & 7));
        }
    }
}

static int bitmap_ink_columns(const uint8_t *glyph)
{
    int max_col = -1;
    for (int row = 0; row < 16; ++row) {
        uint16_t bits = (uint16_t)((glyph[row * 2] << 8) | glyph[row * 2 + 1]);
        for (int col = 15; col > max_col; --col) {
            if (bits & (uint16_t)(0x8000u >> col)) {
                max_col = col;
                break;
            }
        }
    }
    return max_col + 1;
}

/* Repo Shinonome, embedded. Audio titles do not read the card JP16.BIN. */
extern const uint8_t _binary_jp16_bin_start[];
extern const uint8_t _binary_jp16_bin_end[];

static const uint32_t *title_jp_codes;
static const uint8_t *title_jp_bits;
static uint32_t title_jp_count;
static int title_jp_state;

static void title_jp_init(void)
{
    if (title_jp_state != 0) return;
    const uint8_t *buf = _binary_jp16_bin_start;
    size_t size = (size_t)(_binary_jp16_bin_end - _binary_jp16_bin_start);
    uint16_t trails = size >= 18 ? rd16(buf + 8) : 0;
    uint32_t sjis_count = size >= 18 ? rd32(buf + 10) : 0;
    uint32_t glyphs = size >= 18 ? rd32(buf + 14) : 0;
    bool ok = size >= 18 && memcmp(buf, "JP16", 4) == 0 && trails >= 1 && trails <= 188 &&
              sjis_count <= (size - 18) / 2 && sjis_count <= 60u * 188u;
    size_t cursor = 0;
    if (ok) {
        cursor = (18u + (size_t)sjis_count * 2u + 3u) & ~(size_t)3u;
        ok = cursor <= size && glyphs >= 1u && glyphs <= (size - cursor) / 36u;
    }
    if (!ok) {
        title_jp_state = -1;
        ESP_LOGE("box3_font", "embedded JP16 rejected");
        return;
    }
    title_jp_codes = (const uint32_t *)(buf + cursor);
    title_jp_bits = buf + cursor + (size_t)glyphs * 4u;
    title_jp_count = glyphs;
    title_jp_state = 1;
    ESP_LOGI("box3_font", "embedded JP16 %u glyphs", (unsigned)glyphs);
}

static const uint8_t *title_jp_glyph(uint32_t code)
{
    title_jp_init();
    if (title_jp_state != 1) return NULL;
    uint32_t lo = 0;
    uint32_t hi = title_jp_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        uint32_t got = title_jp_codes[mid];
        if (got == code) return title_jp_bits + (size_t)mid * 32u;
        if (got < code) lo = mid + 1u;
        else hi = mid;
    }
    return NULL;
}

title_line_t *text_title_prepare(const char *utf8)
{
    if (!utf8 || !utf8[0]) return NULL;
    uint8_t scratch[TITLE_TEXT_MAX];
    const uint8_t *cursor = NULL;
    const uint8_t *end = NULL;
    bool is_utf8 = true;
    title_stream(utf8, scratch, sizeof(scratch), &cursor, &end, &is_utf8);

    /* Count the cells first so the table is allocated for exactly this name.
       Counting needs no font read: only the fill below touches the card. */
    int count = 0;
    for (const uint8_t *walk = cursor; walk < end && count < TITLE_CELL_MAX;) {
        uint32_t code = 0;
        if (!title_next(&walk, end, &code, is_utf8)) break;
        if (code != 0xFEFF) ++count;
    }
    if (count <= 0) return NULL;

    title_line_t *line = heap_caps_malloc(sizeof(*line) + (size_t)count * sizeof(title_cell_t),
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!line) return NULL;
    line->utf8 = is_utf8;
    line->count = 0;
    line->width = 0;

    while (cursor < end && line->count < count) {
        uint32_t code = 0;
        if (!title_next(&cursor, end, &code, is_utf8)) break;
        if (code == 0xFEFF) continue;
        title_cell_t *cell = &line->cells[line->count];
        memset(cell, 0, sizeof(*cell));
        cell->code = code;
        if (code < 128) {
            cell->kind = TITLE_CELL_ASCII;
            cell->advance = 8;
            memcpy(cell->bits, title_font8x16[code], 16);
            line->width += cell->advance;
            ++line->count;
            continue;
        }
        uint8_t glyph[32] = {0};
        bool got = false;
        if (is_utf8) {
            const uint8_t *jp = title_jp_glyph(jp_alias(code));
            if (jp) {
                memcpy(glyph, jp, 32);
                got = true;
            } else {
                uint8_t raw[32];
                uint8_t high = 0, low = 0;
                ensure_fonts();
                if (unicode_to_gbk(code, &high, &low) && gbk_read(high, low, raw)) {
                    gbk_columns_to_rows(raw, glyph);
                    got = true;
                }
            }
        } else if (code <= 0xFFFF) {
            /* An unmapped byte pair is an index into the GBK bitmap, not a
               character, so JP16 is not consulted for it. */
            uint8_t raw[32];
            ensure_fonts();
            if (gbk_read((uint8_t)(code >> 8), (uint8_t)code, raw)) {
                gbk_columns_to_rows(raw, glyph);
                got = true;
            }
        }
        if (got) {
            cell->kind = TITLE_CELL_BITS;
            memcpy(cell->bits, glyph, 32);
            /* Halfwidth codes are nominally 8 px. Ink past column 7 (U+FF98 is a
               full copy of U+30EA) keeps a 16 px advance so it cannot paint the
               next glyph. Ink that fits stays 8. Fullwidth cells are not shrunk. */
            int nominal = is_utf8 ? glyph_width(code) : 16;
            int ink = bitmap_ink_columns(glyph);
            cell->advance = (uint16_t)(ink > nominal ? 16 : nominal);
        } else {
            cell->kind = TITLE_CELL_ASCII;
            cell->code = '?';
            cell->advance = (uint16_t)(is_utf8 ? glyph_width(code) : 16);
            memcpy(cell->bits, title_font8x16['?'], 16);
        }
        line->width += cell->advance;
        ++line->count;
    }
    if (line->count <= 0) {
        heap_caps_free(line);
        return NULL;
    }
    return line;
}

void text_title_free(title_line_t *line)
{
    if (line) heap_caps_free(line);
}

int text_title_width(const title_line_t *line) { return line ? line->width : 0; }

void text_title_render(const title_line_t *line, uint16_t *dst, int width, int height, int offset)
{
    if (!dst || width < 1 || height < 1) return;
    if (width > TITLE_MAX_W) width = TITLE_MAX_W;
    if (height > TEXT_TITLE_LINE_H) height = TEXT_TITLE_LINE_H;
    for (int i = 0; i < width * height; ++i) dst[i] = TITLE_BG;
    if (!line) return;
    if (offset < 0) offset = 0;
    /* Cells left of the viewport are skipped without being drawn; a cell that
       straddles an edge is drawn anyway and put_pixel() clips the columns outside
       the buffer, so a partial glyph at either edge is correct. */
    int pen = -offset;
    for (int i = 0; i < line->count; ++i) {
        const title_cell_t *cell = &line->cells[i];
        if (pen >= width) break;
        if (pen + (int)cell->advance > 0) {
            if (cell->kind == TITLE_CELL_ASCII) draw_ascii8x16(dst, width, height, pen, 0, cell->bits, TITLE_AUDIO_INK);
            else draw_bits16(dst, width, height, pen, 0, cell->bits, TITLE_AUDIO_INK);
        }
        pen += (int)cell->advance;
    }
}

/* Shift-JIS single-byte halfwidth katakana (JIS X 0201): 0xA1..0xDF. They need
   no trail byte and they count as kana here, otherwise a paragraph of halfwidth
   katakana -- or kanji followed by halfwidth katakana with no hiragana -- looks
   like GBK to prefer_sjis(). */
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
            (*kana_pairs)++;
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

/* GBK text uses lead bytes that Shift-JIS keeps for single-byte kana or does not
   use at all. 0xA1..0xDF is not one of them: Shift-JIS reads those as halfwidth
   katakana on their own, so a run of them must not be pushed back onto the GBK
   path. 0xA0 and 0xFD..0xFE stay GBK-only leads. */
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
        if (lead == 0xA0 || lead >= 0xFD) return true;
        i += 2;
    }
    return false;
}

/* The four cases the review asks to work through by hand, next to the functions
   that decide them:
     1. A4 alone (halfwidth katakana): converted. valid_sjis() counts the single
        byte as kana, so prefer_sjis() short-circuits on kana > 0; promote_sjis()
        maps 0xA1..0xDF to U+FF61 + (byte - 0xA1), so A4 becomes U+FF64. (The
        review's table writes U+FF72 for this row; that offset belongs to B2,
        the conversion decision is the same.)
     2. A legal double-byte kanji followed by A4 and no hiragana: converted --
        the trailing A4 alone already gives kana > 0, so has_gbk_only_lead() is
        never consulted. (This row does need JP16.BIN on the card: sjis_pair()
        returns 0 while the font is missing, so valid_sjis() rejects the kanji
        pair instead. Row 1 never calls sjis_pair() and converts either way.)
     3. ASCII: not converted -- prefer_sjis() returns false on !high.
     4. GBK that valid_sjis() rejects: not converted -- prefer_sjis() returns
        false before the kana / GBK-lead test.
   Known trade-off: a GBK punctuation byte that is also a legal halfwidth
   katakana byte is converted as katakana (docs/媒体.md keeps that). */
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
   cannot be mapped at all, leaving the caller to read the raw bytes.

   Reachability: sdkconfig sets FATFS_CODEPAGE=437 together with
   CONFIG_FATFS_API_ENCODING_UTF_8, so FatFS exports FF_LFN_UNICODE=2 and readdir
   only ever hands back UTF-8; the GBK/Shift-JIS branch below cannot fire today.
   It is kept so a future switch to code page 936 (or an ANSI API encoding), where
   names arrive in the card's OEM encoding again, still renders. */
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
    if (box_w > MEDIA_MAX_W) box_w = MEDIA_MAX_W;
    if (box_h > MEDIA_MAX_H) box_h = MEDIA_MAX_H;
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
