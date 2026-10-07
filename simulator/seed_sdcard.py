# -*- coding: utf-8 -*-
"""Build the simulator's virtual SD card.

The firmware opens "/sdcard/..." and walks /sdcard, MUSIC, PICTURE, VIDEO, TEXT
(media.c) plus /sdcard/SYSTEM/FONT for the font files (text_draw.c). The
simulator's sim_fopen maps those paths under this folder's sdcard/, so this
script lays out a card that looks like a plausible real one. Re-running it
regenerates the sample media; the font files are copied from the repository.

Real media wins: a directory that already has any file in it is left alone, so
dropping your own music into sdcard/MUSIC (any of mp3 / flac / wav, which the
firmware's audio_dec.c decodes) or your own pictures into sdcard/PICTURE and
re-running this script does not add placeholder files next to them. Use
--force-placeholders when you do want the generated ones back.

Usage: python seed_sdcard.py [--root <dir>] [--force-placeholders]
"""
import argparse
import shutil
import struct
import sys
import zlib
from pathlib import Path

from PIL import Image, ImageDraw

from sim_paths import firmware_root

HERE = Path(__file__).resolve().parent
REPO = HERE.parent  # only used to print copied paths relative to their base
FW = firmware_root()


def make_pictures(pics: Path) -> int:
    made = 0

    # 1. A wide gradient PNG: mixed colour handling on the whole picture box.
    img = Image.new("RGB", (640, 480))
    px = img.load()
    for y in range(480):
        for x in range(640):
            px[x, y] = (x * 255 // 639, y * 255 // 479, (x + y) * 255 // 1118)
    img.save(pics / "gradient.png", optimize=True)
    made += 1

    # 2. A large portrait JPEG: the slow-downscale path (1672x941 like the real
    #    card, 1.99 MB class of file).
    big = Image.new("RGB", (1672, 941))
    draw = ImageDraw.Draw(big)
    for i in range(0, 1672, 8):
        draw.line([(i, 0), (1672 - i, 941)], fill=(i % 256, (i * 3) % 256, (i * 7) % 256))
    draw.rectangle([100, 80, 1500, 860], outline=(255, 255, 255), width=6)
    draw.text((140, 110), "BOX3 simulator test picture 1672x941", fill=(255, 255, 255))
    big.save(pics / "big_1672x941.jpg", quality=90)
    made += 1

    # 3. Portrait-orientation PNG: exercises the portrait picture box.
    port = Image.new("RGB", (240, 320))
    d2 = ImageDraw.Draw(port)
    for y in range(0, 320, 20):
        d2.rectangle([0, y, 240, y + 10], fill=(20 + y % 200, 90, 200 - y % 180))
    port.save(pics / "portrait_240x320.png")
    made += 1

    # 4. Small BMP: upscaling path.
    small = Image.new("RGB", (64, 48), (30, 40, 60))
    d3 = ImageDraw.Draw(small)
    d3.ellipse([6, 6, 58, 42], fill=(255, 183, 209))
    d3.ellipse([20, 14, 44, 34], fill=(12, 23, 41))
    small.save(pics / "small_64x48.bmp")
    made += 1

    # 5. Square PNG with hard edges: dithering/scaling artefacts show up clearly.
    check = Image.new("RGB", (300, 300))
    d4 = ImageDraw.Draw(check)
    for y in range(0, 300, 10):
        for x in range(0, 300, 10):
            if (x // 10 + y // 10) % 2 == 0:
                d4.rectangle([x, y, x + 9, y + 9], fill=(255, 255, 255))
    check.save(pics / "checker_300x300.png")
    made += 1

    return made


def make_texts(texts: Path) -> int:
    made = 0
    (texts / "readme_ascii.txt").write_text(
        "BOX3 host simulator\n"
        "===================\n\n"
        "This file is plain ASCII, so it exercises the 16x16 body path without\n"
        "needing any SD font file. Line breaks, wrapping and paging are all\n"
        "visible here.\n\n"
        + "\n".join(f"line {i:03d}: the quick brown fox jumps over the lazy dog" for i in range(1, 41))
        + "\n",
        encoding="ascii",
    )
    made += 1

    (texts / "cjk_utf8.txt").write_text(
        "中文测试文件（UTF-8）\n"
        "第一行：这是一段中文正文。\n"
        "第二行：如果卡上没有 GBK16.FON，汉字会画成问号。\n"
        "第三行：UTF-8 文件走 Unicode 码点路径。\n"
        + "\n".join(f"第 {i} 行：测试换行与分页。" for i in range(4, 25))
        + "\n",
        encoding="utf-8",
    )
    made += 1

    (texts / "cjk_gbk.txt").write_text(
        "GBK 编码测试（GBK bytes）\n中文你好日本测试\n" + "\n".join("测试 %d 行" % i for i in range(1, 21)) + "\n",
        encoding="gbk",
    )
    made += 1

    # Half-width katakana, Shift-JIS: the case the review flagged (P1).
    (texts / "kana_sjis.txt").write_text(
        "ﾊﾝｶｸ ｶﾀｶﾅ SJIS\n" + "\n".join("ﾃｽﾄ %d ｷﾞｮｳ" % i for i in range(1, 21)) + "\n",
        encoding="shift_jis",
    )
    made += 1
    return made


def make_music(music: Path) -> int:
    # Silent placeholders: the simulator used to derive duration and progress from
    # the file size, and never decoded audio at all. It now plays through the
    # firmware's real decoder (audio_dec.c), so a placeholder is only useful for
    # "the list is not empty" -- put real files here to hear something. Real
    # content is protected by the has_files() check in main().
    tracks = [
        ("01_campus_morning.mp3", 3_400_000),
        ("02_long_track_name_that_wraps_in_the_audio_page.mp3", 4_800_000),
        ("03_evening.mp3", 2_100_000),
        ("04_test_tone.mp3", 900_000),
    ]
    for name, size in tracks:
        path = music / name
        with open(path, "wb") as f:
            f.write(b"ID3\x03\x00\x00\x00\x00\x00\x00")
            chunk = bytes(range(256)) * 64
            written = 10
            while written < size:
                n = min(len(chunk), size - written)
                f.write(chunk[:n])
                written += n
    return len(tracks)


def make_video(video: Path) -> int:
    # Video mode in the simulator plays the picture list as frames; the file just
    # has to exist so the list is not empty.
    (video / "clip_one.avi").write_bytes(b"RIFF" + struct.pack("<I", 1024) + b"AVI " + b"\0" * 4096)
    (video / "clip_two.avi").write_bytes(b"RIFF" + struct.pack("<I", 2048) + b"AVI " + b"\0" * 8192)
    return 2


def copy_fonts(fonts: Path) -> list[str]:
    """Copy the font files the repository ships. GBK16.FON is NOT in the repo: the
    simulator must show the same missing-font behaviour the board has."""
    copied = []
    candidates = [
        (FW / "components" / "media" / "third_party" / "font" / "jp16.bin", fonts / "JP16.BIN"),
        (FW / "sdcard" / "SYSTEM" / "FONT" / "JP16.BIN", fonts / "JP16.BIN"),
        (FW / "sdcard" / "SYSTEM" / "FONT" / "UNIGBK.BIN", fonts / "UNIGBK.BIN"),
    ]
    for src, dst in candidates:
        if not src.is_file():
            continue
        if dst.exists() and dst.stat().st_size == src.stat().st_size:
            copied.append(f"{dst.name} (already there)")
            continue
        shutil.copyfile(src, dst)
        copied.append(f"{dst.name} <- {src.relative_to(REPO)}")
    missing = [n for n in ("JP16.BIN", "UNIGBK.BIN", "GBK16.FON") if not (fonts / n).exists()]
    if missing:
        copied.append("missing: " + ", ".join(missing))
    return copied


def has_files(directory: Path) -> bool:
    """True when the directory already holds anything: real media is not touched."""
    return directory.is_dir() and any(p.is_file() for p in directory.iterdir())


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", default=str(HERE / "sdcard"))
    parser.add_argument("--force-placeholders", action="store_true",
                        help="目录里已有文件也照样写占位素材（会与真素材并存）")
    args = parser.parse_args()

    root = Path(args.root)
    pics = root / "PICTURE"
    videos = root / "VIDEO"
    texts = root / "TEXT"
    music = root / "MUSIC"
    fonts = root / "SYSTEM" / "FONT"
    for d in (pics, videos, texts, music, fonts):
        d.mkdir(parents=True, exist_ok=True)

    print(f"card root: {root}")
    # 真素材优先：目录里已经有东西就不往里塞占位文件（尤其是音乐——占位文件不是能解码的音频）。
    for label, directory, make in (("pictures", pics, make_pictures), ("texts", texts, make_texts),
                                   ("music", music, make_music), ("video", videos, make_video)):
        if has_files(directory) and not args.force_placeholders:
            print(f"{label + ':':<10}kept ({sum(1 for p in directory.iterdir() if p.is_file())} file(s) already there)")
            continue
        print(f"{label + ':':<10}{make(directory)}")
    for line in copy_fonts(fonts):
        print(f"font:     {line}")

    total = sum(1 for p in root.rglob("*") if p.is_file())
    size = sum(p.stat().st_size for p in root.rglob("*") if p.is_file())
    print(f"{total} files, {size / 1024 / 1024:.1f} MB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
