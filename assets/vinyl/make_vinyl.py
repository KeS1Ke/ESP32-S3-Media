# -*- coding: utf-8 -*-
"""Build the audio page's vinyl disc and transport glyphs as RGB565A8 blobs.

Blob layout -- byte-identical to ../icons/make_icons.py, and to what
lv_draw_sw_img.c derives for LV_COLOR_FORMAT_RGB565A8: the whole little-endian
RGB565 colour plane first (two bytes per pixel, row major, red in bits 15..11,
green in 10..5, blue in 4..0, low byte first), then the whole 8-bit alpha plane.
Total w*h*3 bytes; alpha 0 is fully transparent, 255 fully opaque.

Determinism: no RNG anywhere.  The irregular look of the groove band comes from
closed-form sinusoids of the ring index, so reruns are byte-stable on any
platform that evaluates the same libm -- the values are then quantised to 5-6-5
and 8-bit alpha, which absorbs anything below that.

Geometry is authored in output-pixel units and sampled on a SUPERSAMPLE grid;
averaging each block therefore anti-aliases every edge (disc rim, label, hole,
grooves) without any per-shape AA code.

Colours are the tokens from ../../components/ui/src/ui_priv.h:16-24.  The disc
ships in both accent identities -- pink (ui_accent_cyan false, the default) and
cyan -- because the label is baked into the bitmap and the Settings toggle flips
the accent the ring, the buttons and the slider are drawn with.  The four
transport glyphs are accent-free.

Usage:
    python make_vinyl.py            # write the six assets
    python make_vinyl.py --check    # rebuild in memory and byte-diff the files
    python make_vinyl.py --preview  # also render preview.png for eyeballing
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent

# --- design tokens (ui_priv.h) ------------------------------------------------
BG_TOP = (0x0A, 0x0E, 0x1F)
BG_BOTTOM = (0x10, 0x1A, 0x38)
PANEL = (0x1A, 0x21, 0x40)
UI_TEXT = (0xF5, 0xF7, 0xFF)
UI_TEXT_MUTED = (0x6B, 0x74, 0x94)
ACCENT_PINK = (0xFF, 0xA8, 0xCB)
ACCENT_PINK_DEEP = (0xD9, 0x6A, 0x9E)
ACCENT_CYAN = (0x5E, 0xE8, 0xF2)
ACCENT_CYAN_DEEP = (0x2F, 0x8F, 0xDD)

# --- disc ---------------------------------------------------------------------
DISC_BODY = (0x0D, 0x0F, 0x16)      # near-black charcoal, the record itself
SPINDLE = (0x12, 0x14, 0x1C)        # the hole is lighter than the groove band
SEPARATOR = (0x05, 0x06, 0x0B)      # dark ring that seats the label
LABEL_DEEP = np.array(ACCENT_PINK_DEEP, float)
LABEL_BRIGHT = np.array(ACCENT_PINK, float)

DISC_SUPERSAMPLE = 6
DISC_EDGE_MARGIN = 1.0              # transparent ring outside the disc
LABEL_RATIO = 0.30                  # label radius / disc radius
SEPARATOR_W = 2.4
GROOVE_LEAD_IN = 0.8
GROOVE_PITCH = 2.05                 # px between rings -> 19 rings at 132, 22 at 150
RIM_W = 2.6                         # smooth lead-out at the outer edge
GROOVE_GAIN = 12.0                  # per-ring peak, minus GROOVE_BIAS below
GROOVE_BIAS = 4.0                   # keeps every ring within +/-8 grey levels
GROOVE_FADE = 0.8
GROOVE_SHARPNESS = 1.7              # >1 thins the rings so they read as hairlines
GROOVE_RING_SEED = 2.399963229728653    # golden angle: spreads ring depths
GROOVE_WOBBLE_SEED = 1.2345             # shifts ring phase, kills stripe banding
GROOVE_WOBBLE = 0.02                    # in units of one pitch
GROOVE_LIT_MIN = 0.55               # grooves are dimmer on the unlit side
GROOVE_LIT_RIPPLE = 0.18            # slow two-lobe variation around the ring
HIGHLIGHT_ANGLE_DEG = -40.0         # 40 deg diagonal; negative = lit from the
                                    # upper right (dy grows downwards in image space)
HIGHLIGHT_GAIN = 8.5                # with SHEEN_GAIN below, total lift <= 12
HIGHLIGHT_SIGMA = 0.44              # fraction of disc radius: wide, low contrast
HIGHLIGHT_OFFSET = 0.22             # band peaks off-centre, on the groove band
                                    # rather than under the label
SHEEN_GAIN = 2.5                    # broad directional shading, lit side up
RIM_SPEC_AMBIENT = 4.5              # thin lit lip all the way round the disc
RIM_SPEC_GAIN = 5.0                 # extra on the lit side; ambient+gain <= 12
RIM_SPEC_W = 1.25
RIM_SHADE = 5.5                     # darker band just inside the rim: edge reads
LABEL_SHEEN = 10.0
LABEL_GRADIENT_SPAN = 0.75          # fraction of label radius the gradient spans
LABEL_EDGE_SHADE = 16.0             # label darkens slightly as it nears its rim
LABEL_BEVEL = 12.0                  # lit arc just inside the label rim
SPINDLE_R = 3.5
SPINDLE_RING = 9.0                  # hairline highlight around the hole

# Brightness budgets the brief pins down.  Asserted rather than trusted so a
# later parameter tweak cannot silently break them.
GROOVE_BUDGET = 8.0                 # +- grey levels of ring-to-ring undulation
HIGHLIGHT_BUDGET = 12.0             # grey levels the specular band may add
assert max(GROOVE_GAIN - GROOVE_BIAS, GROOVE_BIAS) <= GROOVE_BUDGET
assert HIGHLIGHT_GAIN + SHEEN_GAIN <= HIGHLIGHT_BUDGET
assert RIM_SPEC_AMBIENT + RIM_SPEC_GAIN <= HIGHLIGHT_BUDGET
assert LABEL_SHEEN <= HIGHLIGHT_BUDGET and LABEL_BEVEL <= HIGHLIGHT_BUDGET

# --- transport glyphs ---------------------------------------------------------
ICON_EDGE = 24
ICON_COLOR = UI_TEXT
ICON_AA = 1.0                       # width of the analytic coverage ramp, px
ICON_CORNER_R = 0.7
ICON_TOP, ICON_BOTTOM = 4.0, 20.0   # 4 px of clear space above and below
PLAY_APEX_X, PLAY_BASE_X = 18.4, 5.6
TWIN_GAP = 1.0                      # x gap between the twin triangles

# name -> ("disc"|"icon", edge). Two 132 px discs, one per accent colourway: the
# Settings page flips ui_accent_cyan and a label baked in the other colour would
# fight the ring, the buttons and the slider around it. There is deliberately no
# 150 px disc: portrait 240x320 has to fit a title, a clock, the transport row
# and the volume row under the disc, and a 150 px one pushes the ring into them.
ASSETS = (
    ("disc-132", "disc", 132),
    ("disc-132-cyan", "disc", 132),
    ("transport-prev", "icon", ICON_EDGE),
    ("transport-play", "icon", ICON_EDGE),
    ("transport-pause", "icon", ICON_EDGE),
    ("transport-next", "icon", ICON_EDGE),
)

# Centre-label gradient per disc: (deep, bright).
DISC_LABELS = {
    "disc-132": (ACCENT_PINK_DEEP, ACCENT_PINK),
    "disc-132-cyan": (ACCENT_CYAN_DEEP, ACCENT_CYAN),
}


def smoothstep(lo, hi, x):
    t = np.clip((x - lo) / (hi - lo), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


# --------------------------------------------------------------------------
# disc
# --------------------------------------------------------------------------
def disc_plan(size: int) -> tuple:
    """Radii in output pixels, plus the ring count they imply."""
    radius = size / 2.0 - DISC_EDGE_MARGIN
    label_r = radius * LABEL_RATIO
    sep_out = label_r + SEPARATOR_W
    groove_in = sep_out + GROOVE_LEAD_IN
    groove_out = radius - RIM_W
    rings = int(round((groove_out - groove_in) / GROOVE_PITCH))
    if not 18 <= rings <= 30:
        raise ValueError(f"{size}px disc: {rings} groove rings, want 18..30")
    return radius, label_r, sep_out, groove_in, groove_out, rings


def render_disc(size: int, label_deep=None, label_bright=None) -> np.ndarray:
    """Return the disc as an (size, size, 4) uint8 RGBA array."""
    deep = LABEL_DEEP if label_deep is None else np.array(label_deep, float)
    bright = LABEL_BRIGHT if label_bright is None else np.array(label_bright, float)
    ss = DISC_SUPERSAMPLE
    edge = size * ss
    radius, label_r, sep_out, groove_in, groove_out, rings = disc_plan(size)
    pitch = (groove_out - groove_in) / rings

    ys, xs = np.mgrid[0:edge, 0:edge]
    dx = (xs - (edge - 1) / 2.0) / ss
    dy = (ys - (edge - 1) / 2.0) / ss
    r = np.hypot(dx, dy)
    theta = np.arctan2(dy, dx)

    ang = np.deg2rad(HIGHLIGHT_ANGLE_DEG)
    ux, uy = np.cos(ang), np.sin(ang)
    proj = dx * ux + dy * uy
    lit = np.clip(np.cos(theta - ang), -1.0, 1.0)

    lum = SHEEN_GAIN * lit
    # Wide specular band across the disc, well under the 12-level ceiling.
    lum += HIGHLIGHT_GAIN * np.exp(
        -(((proj - HIGHLIGHT_OFFSET * radius) / (HIGHLIGHT_SIGMA * radius)) ** 2)
    )

    # Concentric grooves.  A raised cosine gives one thin ring per pitch; the
    # per-ring depth and the sub-pitch wobble are closed-form "noise" that
    # breaks the strict periodicity a plain sine would show as banding.
    t = (r - groove_in) / pitch
    k = np.floor(t)
    frac = t - k
    wobble = GROOVE_WOBBLE * np.sin(k * GROOVE_WOBBLE_SEED)
    profile = (0.5 * (1.0 + np.cos(2.0 * np.pi * (frac - wobble)))) ** GROOVE_SHARPNESS
    depth = GROOVE_GAIN * (0.5 + 0.5 * np.sin(k * GROOVE_RING_SEED)) - GROOVE_BIAS
    band = smoothstep(groove_in - GROOVE_FADE, groove_in + GROOVE_FADE, r) * (
        1.0 - smoothstep(groove_out - GROOVE_FADE, groove_out + GROOVE_FADE, r)
    )
    # Rings stay concentric (constant pitch) but fade in and out around the
    # circumference; that, not a positional wobble, is what keeps them from
    # reading as flat printed stripes.
    gate = GROOVE_LIT_MIN + (1.0 - GROOVE_LIT_MIN) * np.clip(lit, 0.0, 1.0)
    gate *= 1.0 - GROOVE_LIT_RIPPLE * (0.5 - 0.5 * np.cos(2.0 * theta + 0.8))
    lum += depth * profile * gate * band

    # Outer rim catching the light, over a hairline shadow just inside it: the
    # pair is what makes the silhouette legible on a near-black body.
    rim = r - (radius - 0.55)
    lum += (
        (RIM_SPEC_AMBIENT + RIM_SPEC_GAIN * np.clip(lit, 0.0, 1.0) ** 1.5)
        * np.exp(-((rim / RIM_SPEC_W) ** 2))
        - RIM_SHADE * np.exp(-(((rim + 2.1) / 1.05) ** 2))
    )

    color = np.array(DISC_BODY, float) + lum[..., None]

    # Label: diagonal gradient along the same axis as the specular band, so the
    # printed area agrees with the lighting on the rest of the disc.  The span
    # is shorter than the label radius so the ramp is actually visible instead
    # of hiding in the last few pixels of the rim.
    g = np.clip(0.5 + 0.5 * proj / (label_r * LABEL_GRADIENT_SPAN), 0.0, 1.0)
    label = deep + (bright - deep) * g[..., None]
    label += (LABEL_SHEEN * np.exp(
        -(((proj - HIGHLIGHT_OFFSET * radius) / (HIGHLIGHT_SIGMA * radius)) ** 2)
    ))[..., None]
    label -= (LABEL_EDGE_SHADE * smoothstep(label_r * 0.80, label_r, r))[..., None]
    label += (
        LABEL_BEVEL
        * np.exp(-(((r - (label_r - 0.6)) / 0.9) ** 2))
        * np.clip(lit, 0.0, 1.0)
    )[..., None]
    label = np.clip(label, 0.0, 255.0)

    hole = r <= SPINDLE_R
    sep = (r > label_r) & (r <= sep_out)
    color = np.where((r <= label_r)[..., None] & ~hole[..., None], label, color)
    color = np.where(sep[..., None], np.array(SEPARATOR, float), color)
    color = np.where(hole[..., None], np.array(SPINDLE, float), color)
    color += (
        SPINDLE_RING
        * np.exp(-(((r - (SPINDLE_R + 0.35)) / 0.55) ** 2))
        * np.clip(lit, 0.0, 1.0)
    )[..., None]
    color = np.clip(color, 0.0, 255.0)

    alpha = (r <= radius).astype(float)

    # Box-average the supersampled grid, in premultiplied space so the
    # transparent surround cannot bleed a dark fringe into the rim.
    def blocks(a):
        return a.reshape(size, ss, size, ss, -1).sum(axis=(1, 3)) / (ss * ss)

    out_a = blocks(alpha)[..., 0]
    out_rgb = blocks(color * alpha[..., None]) / np.maximum(out_a, 1e-6)[..., None]
    out_rgb = np.where(out_a[..., None] > 1e-4, out_rgb, np.array(DISC_BODY, float))

    rgba = np.empty((size, size, 4), np.uint8)
    rgba[..., :3] = np.rint(np.clip(out_rgb, 0.0, 255.0)).astype(np.uint8)
    rgba[..., 3] = np.rint(np.clip(out_a * 255.0, 0.0, 255.0)).astype(np.uint8)
    return rgba


# --------------------------------------------------------------------------
# transport glyphs
# --------------------------------------------------------------------------
def sdf_segment(px, py, ax, ay, bx, by):
    vx, vy = bx - ax, by - ay
    wx, wy = px - ax, py - ay
    h = np.clip((wx * vx + wy * vy) / (vx * vx + vy * vy), 0.0, 1.0)
    return np.hypot(wx - h * vx, wy - h * vy)


def sdf_polygon(px, py, verts) -> np.ndarray:
    """Exact signed distance to a simple polygon, negative inside."""
    d = None
    inside = np.zeros(px.shape, bool)
    for i in range(len(verts)):
        ax, ay = verts[i]
        bx, by = verts[(i + 1) % len(verts)]
        d = sdf_segment(px, py, ax, ay, bx, by) if d is None else np.minimum(
            d, sdf_segment(px, py, ax, ay, bx, by)
        )
        # crossing number, x ray to the left
        inside ^= ((ay > py) != (by > py)) & (px < (bx - ax) * (py - ay) / (by - ay) + ax)
    return np.where(inside, -d, d)


def sdf_rounded_box(px, py, cx, cy, hw, hh, r):
    qx = np.abs(px - cx) - (hw - r)
    qy = np.abs(py - cy) - (hh - r)
    return (
        np.hypot(np.maximum(qx, 0.0), np.maximum(qy, 0.0))
        + np.minimum(np.maximum(qx, qy), 0.0)
        - r
    )


def icon_shapes(name: str) -> list:
    """Signed distance field of the glyph, one callable per shape."""
    top, bottom, mid = ICON_TOP, ICON_BOTTOM, (ICON_TOP + ICON_BOTTOM) / 2.0
    if name == "transport-play":
        return [lambda px, py: sdf_polygon(px, py, [
            (PLAY_BASE_X, top), (PLAY_BASE_X, bottom), (PLAY_APEX_X, mid),
        ]) - ICON_CORNER_R]
    if name in ("transport-prev", "transport-next"):
        # Twin triangles: flat base on the outside, tips pointing the way.
        left = name == "transport-prev"
        outer_a, tip_a = (11.6, 5.4) if left else (12.4, 18.6)
        outer_b, tip_b = (18.6, 12.6) if left else (5.4, 11.4)
        return [
            lambda px, py: sdf_polygon(px, py, [
                (outer_a, top), (outer_a, bottom), (tip_a, mid),
            ]) - ICON_CORNER_R,
            lambda px, py: sdf_polygon(px, py, [
                (outer_b, top), (outer_b, bottom), (tip_b, mid),
            ]) - ICON_CORNER_R,
        ]
    if name == "transport-pause":
        bar_w, bar_h, gap = 4.6, (bottom - top) / 2.0, 2.6
        cx = ICON_EDGE / 2.0
        offset = (bar_w + gap) / 2.0
        return [
            lambda px, py, c=cx - offset: sdf_rounded_box(
                px, py, c, mid, bar_w / 2.0, bar_h, 1.7),
            lambda px, py, c=cx + offset: sdf_rounded_box(
                px, py, c, mid, bar_w / 2.0, bar_h, 1.7),
        ]
    raise ValueError(f"unknown icon {name}")


def render_icon(name: str) -> np.ndarray:
    """Return the glyph as a (ICON_EDGE, ICON_EDGE, 4) uint8 RGBA array.

    The colour plane is the token colour everywhere, including fully transparent
    pixels: LVGL may be told to recolour an RGB565A8 image, and it mixes the
    colour plane, not the alpha.
    """
    ys, xs = np.mgrid[0:ICON_EDGE, 0:ICON_EDGE]
    px, py = xs.astype(float), ys.astype(float)
    d = None
    for shape in icon_shapes(name):
        sd = shape(px, py)
        d = sd if d is None else np.minimum(d, sd)
    coverage = np.clip(0.5 - d / ICON_AA, 0.0, 1.0)

    rgba = np.empty((ICON_EDGE, ICON_EDGE, 4), np.uint8)
    rgba[..., :3] = ICON_COLOR
    rgba[..., 3] = np.rint(coverage * 255.0).astype(np.uint8)
    return rgba


# --------------------------------------------------------------------------
# serialisation
# --------------------------------------------------------------------------
def to_blob(rgba: np.ndarray) -> bytes:
    """RGB565 colour plane then 8-bit alpha plane, as LVGL expects."""
    h, w, _ = rgba.shape
    r = rgba[..., 0].astype(np.uint16)
    g = rgba[..., 1].astype(np.uint16)
    b = rgba[..., 2].astype(np.uint16)
    # Round to nearest, not truncate: on a #0d0f16 body a truncated red/blue
    # loses a whole 5-bit step and the disc goes muddy.
    value = (((r * 31 + 127) // 255) << 11) | (((g * 63 + 127) // 255) << 5) | (
        (b * 31 + 127) // 255
    )
    color = value.astype("<u2").tobytes()           # low byte first
    alpha = rgba[..., 3].astype(np.uint8).tobytes()
    blob = color + alpha
    if len(blob) != w * h * 3:
        raise AssertionError(f"{w}x{h}: {len(blob)} bytes, want {w * h * 3}")
    return blob


def blob_to_rgba(blob: bytes, w: int, h: int) -> np.ndarray:
    """Inverse of to_blob, for the preview: what the panel will actually show."""
    value = np.frombuffer(blob[: w * h * 2], dtype="<u2").reshape(h, w)
    r5, g6, b5 = (value >> 11) & 0x1F, (value >> 5) & 0x3F, value & 0x1F
    rgb = np.stack(
        [(r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2)], -1
    ).astype(np.uint8)
    alpha = np.frombuffer(blob[w * h * 2 :], dtype=np.uint8).reshape(h, w)[..., None]
    return np.concatenate([rgb, alpha], -1)


def build_all() -> dict:
    blobs = {}
    for name, kind, edge in ASSETS:
        if kind == "disc":
            deep, bright = DISC_LABELS[name]
            rgba = render_disc(edge, deep, bright)
        else:
            rgba = render_icon(name)
        blob = to_blob(rgba)
        assert len(blob) == edge * edge * 3, f"{name}: bad blob size"
        blobs[name] = (edge, blob)
    return blobs


# --------------------------------------------------------------------------
# preview
# --------------------------------------------------------------------------
PREVIEW_W, PREVIEW_H = 1010, 540
ZOOM = 2                            # disc zoom in the preview
ICON_ZOOM = 4


def _font(size: int):
    try:
        return ImageFont.load_default(size=size)
    except Exception:               # very old Pillow: no scalable default
        return ImageFont.load_default()


def write_preview(blobs: dict, out: Path) -> None:
    top = np.array(BG_TOP, float)
    bottom = np.array(BG_BOTTOM, float)
    ramp = np.linspace(0.0, 1.0, PREVIEW_H)[:, None, None]
    bg = np.rint(top + (bottom - top) * ramp).astype(np.uint8)
    bg = np.repeat(bg, PREVIEW_W, axis=1)
    canvas = Image.fromarray(
        np.concatenate([bg, np.full((PREVIEW_H, PREVIEW_W, 1), 255, np.uint8)], -1), "RGBA"
    )
    draw = ImageDraw.Draw(canvas)
    small, normal = _font(13), _font(15)

    def put(name: str, x: int, y: int, scale: int = 1, box: bool = False) -> None:
        edge, blob = blobs[name]
        img = Image.fromarray(blob_to_rgba(blob, edge, edge), "RGBA")
        if scale > 1:
            img = img.resize((edge * scale, edge * scale), Image.NEAREST)
        canvas.alpha_composite(img, (x, y))
        if box:                     # exact blob bounds, so the size is provable
            draw.rectangle([x, y, x + edge - 1, y + edge - 1], outline=PANEL)

    draw.text((16, 8), "vinyl assets - RGB565A8 - 1:1 left, nearest-neighbour zoom right",
              font=normal, fill=UI_TEXT)

    put("disc-132-cyan", 16, 34, box=True)
    draw.text((16, 192), "132 cyan", font=small, fill=UI_TEXT_MUTED)
    put("disc-132", 168, 34, box=True)
    draw.text((168, 192), "132 pink", font=small, fill=UI_TEXT_MUTED)
    draw.text((16, 216), f"52272 B = 132x132 ({disc_plan(132)[-1]} rings)   "
                         f"1728 B = 24x24 icon", font=small, fill=UI_TEXT_MUTED)
    put("disc-132", 320, 34, scale=ZOOM)
    draw.text((320, 340), f"disc-132 at {ZOOM}x nearest", font=small, fill=UI_TEXT_MUTED)

    for i, name in enumerate(("transport-prev", "transport-play", "transport-pause", "transport-next")):
        put(name, 16 + i * 44, 356, box=True)
    draw.text((16, 384), "transport-*.rgb565a8  24x24  1728 B each (1:1)",
              font=small, fill=UI_TEXT_MUTED)
    for i, name in enumerate(("transport-prev", "transport-play", "transport-pause", "transport-next")):
        put(name, 16 + i * 120, 406, scale=ICON_ZOOM)
    draw.text((16, 504), f"same four at {ICON_ZOOM}x", font=small, fill=UI_TEXT_MUTED)

    # Radial slice of the disc at 3x: label rim, separator, grooves, outer rim.
    detail, crop, z = 180, (6, 36, 66, 96), 3
    edge, blob = blobs["disc-132-cyan"]
    img = Image.fromarray(blob_to_rgba(blob, edge, edge), "RGBA").crop(crop)
    canvas.alpha_composite(img.resize((detail, detail), Image.NEAREST), (820, 34))
    draw.rectangle([820, 34, 820 + detail - 1, 34 + detail - 1], outline=PANEL)
    draw.text((820, 220), f"centre-to-rim slice {z}x (cyan)", font=small, fill=UI_TEXT_MUTED)

    canvas.convert("RGB").save(out)
    print(f"preview: {out}")


# --------------------------------------------------------------------------
def main() -> int:
    args = sys.argv[1:]
    unknown = [a for a in args if a not in ("--check", "--preview")]
    if unknown:
        print(f"ERROR: unknown argument(s) {unknown}", file=sys.stderr)
        return 2

    blobs = build_all()

    if "--check" in args:
        stale = 0
        for name, (edge, blob) in blobs.items():
            path = HERE / f"{name}.rgb565a8"
            want = edge * edge * 3
            if not path.exists():
                print(f"{path.name}: MISSING")
                stale += 1
                continue
            found = path.read_bytes()
            if len(found) != want:
                print(f"{path.name}: WRONG SIZE {len(found)} != {want}")
                stale += 1
            elif found != blob:
                print(f"{path.name}: STALE ({want} bytes, differs from regenerated)")
                stale += 1
            else:
                print(f"{path.name}: current ({want} bytes)")
        return 1 if stale else 0

    for name, (edge, blob) in blobs.items():
        out = HERE / f"{name}.rgb565a8"
        out.write_bytes(blob)
        note = f", {disc_plan(edge)[-1]} rings" if name.startswith("disc-") else ""
        print(f"{out.name}: {len(blob)} bytes ({edge}x{edge} RGB565A8{note})")

    if "--preview" in args:
        write_preview(blobs, HERE / "preview.png")
    return 0


if __name__ == "__main__":
    sys.exit(main())
