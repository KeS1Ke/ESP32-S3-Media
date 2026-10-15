"""Compile production functions with small host stubs; no simulator/IDF needed."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def function(path, name):
    source = (ROOT / path).read_text()
    pos = source.index(name + '(')
    start = source.rfind('\n', 0, pos) + 1
    brace = source.index('{', pos)
    depth = 1
    end = brace + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


def main():
    text_path = 'components/media/src/text_draw.c'
    source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint8_t card[32];
static bool readable = true;
static bool gbk_read(uint8_t high, uint8_t low, uint8_t *glyph) {
    (void)high; (void)low;
    if (!readable) return false;
    memcpy(glyph, card, 32); return true;
}
static void put_pixel(uint16_t *dst, int w, int h, int x, int y, uint16_t c) {
    if (x >= 0 && y >= 0 && x < w && y < h) dst[y*w+x] = c;
}
static int locked;
#define portENTER_CRITICAL(lock) do { (void)(lock); assert(!locked); locked = 1; } while (0)
#define portEXIT_CRITICAL(lock) do { (void)(lock); assert(locked); locked = 0; } while (0)
static int title_mux;
#define TEXT_TITLE_LINE_H 16
static uint16_t pixels[2][64];
static uint16_t *audio_title[2] = {pixels[0], pixels[1]};
static int audio_title_id = 1, audio_title_front = 0, audio_title_front_w = 4;
static int copies;
static void *counted_copy(void *dst, const void *src, size_t n) {
    assert(locked); ++copies; return memcpy(dst, src, n);
}
typedef unsigned TickType_t;
#define pdMS_TO_TICKS(ms) ((ms) / 10)
#define CAMERA_STATE_ERROR 4
static bool s_stop;
static int state;
static unsigned delays, last_delay;
static void set_state(int value) { state = value; }
static void vTaskDelay(TickType_t ticks) { assert(ticks > 0); ++delays; last_delay = ticks; }
'''
    for name in ['draw_bits16', 'gbk_columns_to_rows', 'draw_gbk']:
        source += '\n' + function(text_path, name)
    source += '\n#define memcpy counted_copy\n'
    source += function('components/media/src/media.c', 'media_audio_title_copy')
    source += '\n#undef memcpy\n'
    source += function('components/camera/src/camera_dvp.c', 'frame_failed')
    source += r'''
int main(void) {
    /* Every one-hot glyph catches transposition, byte order and bit order. */
    for (int y = 0; y < 16; ++y) for (int x = 0; x < 16; ++x) {
        uint16_t dst[256] = {0};
        memset(card, 0, sizeof(card));
        card[x*2+y/8] = (uint8_t)(0x80u >> (y%8));
        assert(draw_gbk(dst, 16, 16, 0, 0, 0x81, 0x40, 7));
        for (int i = 0; i < 256; ++i) assert(dst[i] == (i == y*16+x ? 7 : 0));
    }
    uint16_t dst[256];
    for (int i = 0; i < 256; ++i) dst[i] = 99;
    readable = false;
    assert(!draw_gbk(dst, 16, 16, 0, 0, 0x81, 0x40, 7));
    for (int i = 0; i < 256; ++i) assert(dst[i] == 99);
    for (int i = 0; i < 64; ++i) { pixels[0][i] = i; pixels[1][i] = 100+i; }
    int w = -2, h = -2, id = -2;
    assert(media_audio_title_copy(-1, dst, 4, 16, &w, &h, &id));
    assert(w == 4 && h == 16 && id == 1 && copies == 1 && !locked);
    assert(memcmp(dst, pixels[0], sizeof(pixels[0])) == 0);
    for (int n = 0; n < 25; ++n) assert(!media_audio_title_copy(id, dst, 4, 16, &w, &h, &id));
    assert(copies == 1 && w == 4 && h == 16 && id == 1 && !locked);
    audio_title_front = 1; audio_title_id = 2;
    assert(!media_audio_title_copy(id, dst, 3, 16, &w, &h, &id));
    assert(!media_audio_title_copy(id, dst, 4, 15, &w, &h, &id));
    assert(copies == 1 && id == 1 && !locked);
    assert(memcmp(dst, pixels[0], sizeof(pixels[0])) == 0);
    assert(media_audio_title_copy(id, dst, 4, 16, &w, &h, &id));
    assert(copies == 2 && id == 2 && !locked);
    assert(memcmp(dst, pixels[1], sizeof(pixels[1])) == 0);
    audio_title_front = -1;
    assert(!media_audio_title_copy(-1, dst, 4, 16, &w, &h, &id));
    assert(!media_audio_title_copy(-1, NULL, 4, 16, &w, &h, &id));
    assert(!locked && copies == 2);
    int bad = 0;
    for (int i = 0; i < 9; ++i) frame_failed(&bad);
    assert(bad == 9 && state == 0 && last_delay == 2);
    frame_failed(&bad);
    assert(bad == 10 && state == CAMERA_STATE_ERROR && last_delay == 10);
    for (int i = 0; i < 1000; ++i) frame_failed(&bad);
    assert(bad == 10 && delays == 1010);
    bad = 0; state = 0; s_stop = true;
    for (int i = 0; i < 10; ++i) frame_failed(&bad);
    assert(state == 0);
    puts("PASS: GBK 256 pixel positions + missing glyph; title version/capacity/buffer guards; camera backoff/saturation/stop");
}
'''
    with tempfile.TemporaryDirectory(prefix='box3-audit-') as work:
        path = Path(work)
        (path / 'audit.c').write_text(source)
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c17', '-Wall', '-Wextra', '-Werror',
                        str(path / 'audit.c'), '-o', str(path / 'audit')], check=True)
        subprocess.run([str(path / 'audit')], check=True)


if __name__ == '__main__':
    main()
