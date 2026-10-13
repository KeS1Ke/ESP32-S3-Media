# Licensing

This repository's own source code is under the MIT License — see [`../LICENSE`](../LICENSE).

Four other things are **not** covered by that MIT grant and are listed here instead:

- **bundled third-party source** under `components/media/third_party/` — each file keeps its own
  permissive licence (they are all public-domain or MIT-class, so they are MIT-compatible);
- **camera dependencies** — `espressif/esp32-camera` pulled from the ESP Component Registry, and the
  simulator-only `stb_image_write.h` — see below;
- **bitmap fonts** shipped with the firmware and on the SD card;
- **artwork** — one CC BY 3.0 illustration (gallery placeholder) that carries an attribution requirement,
  a user-supplied menu wallpaper authorized by the owner for this repository (not under CC),
  plus two sets of generated images that are ours and need no attribution.

Chinese version: [`LICENSING.zh-CN.md`](LICENSING.zh-CN.md).

## Bundled third-party source

Nothing here is modified except where noted. All of these are permissive and compatible with the
project's MIT licence; the copyright notices are retained in the files themselves.

| File | Licence | Notes |
| --- | --- | --- |
| `components/media/third_party/dr_flac.h` | Public domain **or** MIT-0 (author's choice) | FLAC decoder, mackron/dr_libs |
| `components/media/third_party/minimp3.h` | CC0 / public-domain dedication | MP3 decoder, lieff/minimp3 |
| `components/media/third_party/pngle/{pngle.c,pngle.h}` | MIT | kikuchan/pngle |
| `components/media/third_party/pngle/miniz.{c,h}` | Public domain (Unlicense) | miniz 1.15, richgel999/miniz |
| `components/media/third_party/tjpgd/*` | ChaN's TJpgDec terms: no restriction on use, **redistributions of source must retain the copyright notice** | JPEG decoder, ChaN |
| `components/media/third_party/font/font8x8_basic.h` | Public domain | IBM VGA 8×8 glyphs |

`pngle` bundles `miniz`, and this project renames `tinfl`/`mz_*` symbols so that pngle binds to the
copy compiled from source here rather than to a second copy. That rename is the only local edit.


## Camera dependencies

Verified **2026-10-12**.

| Component | Where | Licence | Notes |
| --- | --- | --- | --- |
| [`espressif/esp32-camera`](https://components.espressif.com/components/espressif/esp32-camera) `^2.1.8` | Firmware; declared in `components/camera/idf_component.yml`, fetched by the IDF component manager (not vendored) | **Apache-2.0** (registry licence page for v2.1.8) | GC0308 DVP driver and `fmt2jpg` JPEG encoder. Compatible with the project's MIT when the licence text and copyright / NOTICE obligations are retained in distributions. |
| `simulator/host/stb_image_write.h` v1.16 | **Simulator only** (host JPEG encoder for captures); not compiled into the firmware | **Public domain (Unlicense) or MIT**, author's choice (Sean Barrett; licence block at the end of the header) | Unmodified; the licence text stays in the file. |

Firmware docs: [`docs/en/camera.md`](../docs/en/camera.md), [`docs/en/board.md`](../docs/en/board.md#on-board-camera-gc0308-j8).

## Bitmap fonts

| File | Licence | Notes |
| --- | --- | --- |
| `components/media/third_party/font/title_font8x16.h` | Project MIT licence | Original thin 8×16 Latin bitmaps for Audio titles; no external font extraction. |
| `components/media/third_party/font/jp16.bin` | Public domain | Shinonome Gothic 16 (東雲ゴシック), the Japanese 16×16 bitmap font — the copy embedded in the firmware. 272420 bytes, byte-identical to the SD-card copy below. |
| `sdcard/SYSTEM/FONT/JP16.BIN` | Public domain | The same font, the copy that goes on the card: 272420 bytes, byte-identical to the embedded copy above. `docs/媒体.md` describes the font and its lookup order. |
| `sdcard/SYSTEM/FONT/UNIGBK.BIN` | Derived from FatFS `cc936.c` (ChaN, permissive) | Exported from FatFS's `uni2oem` / `oem2uni` tables: Unicode ↔ GBK, 174336 bytes. |
| `GBK16.FON` | **not shipped with this repository** | Required on the SD card for Chinese glyphs; the firmware does not carry it and does not write it. |


## Menu wallpaper (user-supplied, authorized for this repository)

- Work: `source/menu-bg.png` — user-supplied illustration (mecha standing before a black hole / accretion disk).
- Source: provided by the device owner / commander and **authorized for inclusion and redistribution in this
  repository** with the firmware. It is **not** a Creative Commons work; do not claim CC licensing for it.
- Changes: denoised / sharpened / lightly CLAHE'd, then cover-cropped and converted to RGB565.
  Landscape is `menu-bg-320x240.rgb565`. Portrait is `menu-bg-240x320.rgb565`. Both embedded images are
  153600 bytes. Bound only by `ui_menu.c` (main menu fullscreen background).
- The older `school-*.rgb565` campus art remains embedded as the **Gallery placeholder only** and stays
  under CC BY 3.0 (see below).

## Anime school background

- Work: `source/school.png` by Homunculus, “Anime School Background”
- Source: https://opengameart.org/content/anime-school-background
- License: Creative Commons Attribution 3.0 Unported (CC BY 3.0), https://creativecommons.org/licenses/by/3.0/
- Changes: resized and converted to RGB565. Landscape is `school-320x240.rgb565`. Portrait is `school-240x320.rgb565`. Both embedded images are 153600 bytes.

The attribution and license above apply to the retained source PNG and both converted RGB565 images
(still embedded for the Gallery demo image; the main menu uses `menu-bg-*` instead). Firmware docs: `docs/构建与素材.md`.

## Menu icons

The four menu tiles are composited by `icons/make_icons.py`: a vertical gradient, an iOS-style
squircle mask (corner radius 22.37% of the tile, drawn at 4x and downsampled), a white glyph and a
baked drop shadow. The glyphs are the rounded Material Symbols from Google's icon set:

- Work: Material Symbols `home`, `image`, `music_note`, `settings`
- Source: https://github.com/google/material-design-icons (`png/.../materialiconsround/48dp/2x`)
- License: Apache License 2.0, https://github.com/google/material-design-icons/blob/master/LICENSE
- Changes: trimmed to their alpha bounding box, recoloured white and scaled into the 56 px tile.
  The outputs are `icons/icon-*.rgb565a8` (66x66, 13068 bytes each: 66*66*2 bytes of colour,
  then 66*66 bytes of alpha).

The per-tile gradient colours are the `TILES` table in `icons/make_icons.py`. The four blobs are
embedded by `components/ui/CMakeLists.txt` (IDF `EMBED_FILES`) and bound in `ui_menu.c`; the menu
used LVGL's built-in symbol font before that. Firmware docs: `docs/构建与素材.md`.

## Audio page: vinyl disc and transport glyphs

No third-party material. `vinyl/make_vinyl.py` draws the 132x132 record and the four 24x24 transport
glyphs itself (concentric grooves, a soft specular band, a gradient centre label, a spindle hole; the
glyphs are analytic rounded shapes rasterised on a supersampled grid). The outputs are
`vinyl/disc-132.rgb565a8` and `vinyl/disc-132-cyan.rgb565a8` (52272 bytes each, differing only in the
baked centre-label colour so the page can follow the Settings accent toggle) plus
`vinyl/transport-{prev,play,pause,next}.rgb565a8` (1728 bytes each). Since nothing is copied from an
external work, no attribution is required and no licence file applies; the script is the source of
truth for the artwork.

The same generators are mirrored into `simulator/gen_assets.py` for the host build. Firmware docs:
`docs/构建与素材.md`.

## Wi-Fi provisioning libraries (linked, not bundled)

- lwIP (via ESP-IDF `components/lwip`): BSD-3-Clause, Copyright (c) 2001, 2002 Swedish Institute of Computer Science. Used for the captive DNS socket and the network stack. Verified from `components/lwip/lwip/COPYING` in the local ESP-IDF.
- QR Code generator by Project Nayuki, bundled in LVGL as `src/libs/qrcode/qrcodegen.c` and used through `lv_qrcode` (`CONFIG_LV_USE_QRCODE=y`): MIT License, Copyright (c) Project Nayuki. Verified from the file header.
- `components/wifi/web/portal.html` is written for this project and loads no external CDN or fonts.
