# -*- coding: utf-8 -*-
"""Build the seven menu icons: iOS-style app tiles, composited here from a gradient,
a squircle mask and a white Material Symbols glyph (source/*.png, Apache-2.0 --
see ../LICENSING.md). The video and modules glyphs are drawn for this repository;
see ../LICENSING.md.

Each output is a ICON_EDGE x ICON_EDGE blob stored the way LVGL expects
LV_COLOR_FORMAT_RGB565A8: the whole little-endian RGB565 colour plane first, then
the whole 8-bit alpha plane. lv_draw_sw_img.c derives the alpha stride as half the
colour stride and says the image "should be generated in this way too", so this
file is the single place that layout is produced.

The tile (TILE px, corner radius 22.37% like an app icon) sits in the middle of the
blob with MARGIN px of transparent room around it, which is where the baked drop
shadow goes. Baking it keeps ui_menu.c's button itself invisible: the picture is
the button.

Usage:
    python make_icons.py            # regenerate icon-*.rgb565a8
    python make_icons.py --check    # verify the committed blobs are current
    python make_icons.py --preview  # also render the menu over the real background
"""
import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

HERE = Path(__file__).resolve().parent
SOURCE = HERE / "source"
BACKGROUND = HERE.parent / "school-320x240.rgb565"

ICON_EDGE = 66          # blob edge; ui_menu.c draws it 1:1 on a 66x66 button
TILE = 56               # the app icon itself
MARGIN = (ICON_EDGE - TILE) // 2
SUPERSAMPLE = 4
CORNER_RATIO = 0.2237   # iOS icon corner radius relative to the tile edge
SHADOW_ALPHA = 120
SHADOW_BLUR = 3.0       # in output pixels

# top/bottom gradient colours per tile, and how much of the tile the glyph fills
TILES = {
    "home": {"top": (0x5A, 0xC8, 0xFA), "bottom": (0x0A, 0x84, 0xFF), "glyph": 0.58},
    "gallery": {"top": (0xFF, 0xD6, 0x0A), "bottom": (0xFF, 0x9F, 0x0A), "glyph": 0.60},
    # Video: violet play tile (drawn for this repository, not a Material glyph).
    "video": {"top": (0xB0, 0x6C, 0xFF), "bottom": (0x6A, 0x1F, 0xD6), "glyph": 0.58},
    "audio": {"top": (0xFF, 0x64, 0x82), "bottom": (0xFA, 0x23, 0x3B), "glyph": 0.60},
    "camera": {"top": (0x64, 0xD2, 0xFF), "bottom": (0x00, 0x8E, 0xD6), "glyph": 0.60},
    "settings": {"top": (0xB4, 0xBA, 0xC4), "bottom": (0x64, 0x68, 0x6F), "glyph": 0.60},
    # Plans: teal/indigo subscriptions tile (Material-style stack + monitor).
    "plans": {"top": (0x64, 0xD2, 0xFF), "bottom": (0x58, 0x56, 0xD6), "glyph": 0.62},
    # Modules: green sliders tile (drawn for this repository, like video).
    "modules": {"top": (0x5A, 0xE0, 0x8A), "bottom": (0x0E, 0x9D, 0x58), "glyph": 0.60},
}
ICONS = ("settings", "gallery", "video", "audio", "camera", "plans", "modules")
BLOB_BYTES = ICON_EDGE * ICON_EDGE * 3


def compose(spec: dict, glyph_path: Path) -> Image.Image:
    ss = SUPERSAMPLE
    edge = ICON_EDGE * ss
    tile = TILE * ss
    margin = MARGIN * ss
    radius = round(tile * CORNER_RATIO)

    # Drop shadow, painted under the tile in the transparent margin.
    shadow = Image.new("L", (edge, edge), 0)
    ImageDraw.Draw(shadow).rounded_rectangle(
        [margin, margin + 2 * ss, margin + tile - 1, margin + tile - 1 + 2 * ss],
        radius=radius,
        fill=SHADOW_ALPHA,
    )
    shadow = shadow.filter(ImageFilter.GaussianBlur(SHADOW_BLUR * ss))

    # Gradient, clipped to the squircle.
    gradient = Image.new("RGBA", (tile, tile))
    rows = []
    for y in range(tile):
        t = y / (tile - 1)
        rows += [tuple(round(a + (b - a) * t) for a, b in zip(spec["top"], spec["bottom"])) + (255,)] * tile
    gradient.putdata(rows)
    squircle = Image.new("L", (tile, tile), 0)
    ImageDraw.Draw(squircle).rounded_rectangle([0, 0, tile - 1, tile - 1], radius=radius, fill=255)
    tile_img = Image.new("RGBA", (tile, tile), (0, 0, 0, 0))
    tile_img.paste(gradient, (0, 0), squircle)

    # White glyph, trimmed and fitted so the four tiles look optically equal.
    glyph = Image.open(glyph_path).convert("RGBA")
    glyph = glyph.crop(glyph.getchannel("A").getbbox())
    target = round(tile * spec["glyph"])
    scale = target / max(glyph.size)
    glyph = glyph.resize(
        (max(1, round(glyph.width * scale)), max(1, round(glyph.height * scale))), Image.LANCZOS
    )
    white = Image.new("RGBA", glyph.size, (255, 255, 255, 0))
    white.putalpha(glyph.getchannel("A"))
    tile_img.paste(white, ((tile - glyph.width) // 2, (tile - glyph.height) // 2), white)

    canvas = Image.new("RGBA", (edge, edge), (0, 0, 0, 0))
    canvas.paste(Image.new("RGBA", (edge, edge), (0, 0, 0, 255)), (0, 0), shadow)
    canvas.paste(tile_img, (margin, margin), tile_img)
    return canvas.resize((ICON_EDGE, ICON_EDGE), Image.LANCZOS)


def to_blob(image: Image.Image) -> bytes:
    raw = image.tobytes()  # RGBA, four bytes per pixel
    color = bytearray()
    alpha = bytearray()
    for i in range(ICON_EDGE * ICON_EDGE):
        r, g, b, a = raw[i * 4 : i * 4 + 4]
        color += struct.pack("<H", ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
        alpha.append(a)
    assert len(color) == ICON_EDGE * ICON_EDGE * 2 and len(alpha) == ICON_EDGE * ICON_EDGE
    return bytes(color + alpha)


def rgb565_at(data: bytes, offset: int) -> tuple:
    value = data[offset] | (data[offset + 1] << 8)
    return (((value >> 11) & 0x1F) << 3, ((value >> 5) & 0x3F) << 2, (value & 0x1F) << 3)


def write_preview(blobs: dict, out: Path) -> None:
    """Composite the decoded blobs over the real menu background, at the exact
    positions and wash ui_menu.c uses for seven enabled modules (buttons 66x66
    on 74 px centres, 12 px off the bottom edge, screen covered by a 20%
    #10203b wash)."""
    data = BACKGROUND.read_bytes()
    background = Image.new("RGB", (320, 240))
    background.putdata([rgb565_at(data, i) for i in range(0, len(data), 2)])
    wash = Image.new("RGB", background.size, (0x10, 0x20, 0x3B))
    background = Image.blend(background, wash, 0.2).convert("RGBA")

    # Landscape 4+3 preview (mirrors ui_menu.c with all seven modules enabled).
    pos = [(-111, -82), (-37, -82), (37, -82), (111, -82), (-74, -12), (0, -12), (74, -12)]
    for index, name in enumerate(ICONS):
        blob = blobs[name]
        color = blob[: ICON_EDGE * ICON_EDGE * 2]
        alpha = blob[ICON_EDGE * ICON_EDGE * 2 :]
        icon = Image.new("RGBA", (ICON_EDGE, ICON_EDGE))
        for i in range(ICON_EDGE * ICON_EDGE):
            r, g, b = rgb565_at(color, i * 2)
            icon.putpixel((i % ICON_EDGE, i // ICON_EDGE), (r, g, b, alpha[i]))
        ox, oy = pos[index]
        center_x = 160 + ox
        center_y = 240 + oy - ICON_EDGE // 2
        background.alpha_composite(icon, (center_x - ICON_EDGE // 2, center_y - ICON_EDGE // 2))

    background.convert("RGB").resize((640, 480), Image.NEAREST).save(out)
    print(f"preview: {out}")


def main() -> int:
    args = sys.argv[1:]
    blobs = {}
    for name in ICONS:
        glyph = SOURCE / f"{name}.png"
        if not glyph.exists():
            print(f"ERROR: {glyph} is missing", file=sys.stderr)
            return 1
        blobs[name] = to_blob(compose(TILES[name], glyph))

    if "--check" in args:
        stale = [n for n, blob in blobs.items() if (HERE / f"icon-{n}.rgb565a8").read_bytes() != blob]
        for name in ICONS:
            print(f"icon-{name}.rgb565a8: {'stale' if name in stale else 'current'}")
        return 1 if stale else 0

    for name, blob in blobs.items():
        out = HERE / f"icon-{name}.rgb565a8"
        out.write_bytes(blob)
        print(f"{out.name}: {len(blob)} bytes ({ICON_EDGE}x{ICON_EDGE} RGB565A8)")
    if "--preview" in args:
        write_preview(blobs, HERE / "preview.png")
    return 0


if __name__ == "__main__":
    sys.exit(main())
