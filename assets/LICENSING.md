# Asset licensing

## Anime school background

- Work: `source/school.png` by Homunculus, “Anime School Background”
- Source: https://opengameart.org/content/anime-school-background
- License: Creative Commons Attribution 3.0 Unported (CC BY 3.0), https://creativecommons.org/licenses/by/3.0/
- Changes: resized and converted to RGB565. Landscape is `school-320x240.rgb565`. Portrait is `school-240x320.rgb565`. Both embedded images are 153600 bytes.

The attribution and license above apply to the retained source PNG and both converted RGB565 images. Firmware docs: `docs/构建与素材.md`.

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
