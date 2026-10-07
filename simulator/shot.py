# -*- coding: utf-8 -*-
"""Pure-python frame.bin -> PNG (no Pillow; pip is sandbox-blocked here).

    python shot.py [out.png] [scale]     # default shot.png, nearest-neighbour x2
"""
import struct
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent


def rgb565_to_rgb888(pixels: bytes) -> bytes:
    out = bytearray(len(pixels) // 2 * 3)
    j = 0
    for i in range(0, len(pixels), 2):
        v = pixels[i] | (pixels[i + 1] << 8)
        r5 = (v >> 11) & 31
        g6 = (v >> 5) & 63
        b5 = v & 31
        out[j] = (r5 << 3) | (r5 >> 2)
        out[j + 1] = (g6 << 2) | (g6 >> 4)
        out[j + 2] = (b5 << 3) | (b5 >> 2)
        j += 3
    return bytes(out)


def write_png(path: str, w: int, h: int, rgb: bytes, scale: int) -> None:
    def chunk(tag: bytes, data: bytes) -> bytes:
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    if scale > 1:
        rows = []
        stride = w * 3
        for y in range(h):
            row = rgb[y * stride:(y + 1) * stride]
            wide = b"".join(row[x * 3:x * 3 + 3] * scale for x in range(w))
            for _ in range(scale):
                rows.append(wide)
        w, h = w * scale, h * scale
        rgb = b"".join(rows)
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))
    Path(path).write_bytes(png)


def main() -> int:
    out = sys.argv[1] if len(sys.argv) > 1 else "shot.png"
    scale = int(sys.argv[2]) if len(sys.argv) > 2 else 2
    data = (HERE / "frame.bin").read_bytes()
    if data[:4] != b"BX3F":
        raise SystemExit("frame.bin is not a frame")
    w, h, seq, page = struct.unpack_from("<4I", data, 4)
    write_png(out, w, h, rgb565_to_rgb888(data[32:32 + w * h * 2]), scale)
    print(f"{out}: {w}x{h} seq={seq} page={page} scale={scale}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
