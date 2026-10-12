# -*- coding: utf-8 -*-
"""Drive the running BOX3 simulator from the command line.

The simulator has no console interface of its own: it reads input from
events.jsonl and publishes finished refreshes to frame.bin. This script is the
command-line side of that contract (the browser page is the interactive side).

Usage:
  python sim_ctl.py shot [out.png]        # frame.bin -> PNG (default shot.png)
  python sim_ctl.py click <x> <y>         # tap at device coordinates
  python sim_ctl.py drag <x1> <y1> <x2> <y2>
  python sim_ctl.py orient <0-3>          # 0 landscape 1 portrait 2 landscape-inv 3 portrait-inv
  python sim_ctl.py key esc|k0|k1|k2      # raw key pulse (short); page map in ui_shell / PR #3
  python sim_ctl.py state                 # decode the frame header
  python sim_ctl.py quit                  # stop the simulator
"""
import json
import struct
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
FRAME = HERE / "frame.bin"
EVENTS = HERE / "events.jsonl"

MAGIC = b"BX3F"
# Numeric ids match ui_page_t (PAGE_SETTINGS=4 kept). Shell redirects Settings→Home
# before create, so a live frame after that path reports page "home", not "settings".
PAGES = {0: "menu", 1: "home", 2: "gallery", 3: "audio", 4: "settings"}
ORIENTS = {0: "landscape", 1: "portrait", 2: "landscape-inv", 3: "portrait-inv"}
MODES = {0: "pics", 1: "video", 2: "text"}


def read_frame() -> tuple[dict, bytes]:
    data = FRAME.read_bytes()
    if len(data) < 32 or data[:4] != MAGIC:
        raise SystemExit(f"{FRAME} is not a frame (len={len(data)})")
    w, h, seq, page, orient, flags, mode = struct.unpack_from("<7I", data, 4)
    expected = 32 + w * h * 2
    if len(data) != expected:
        raise SystemExit(f"frame is {len(data)} bytes, expected {expected} for {w}x{h}")
    return (
        {
            "w": w, "h": h, "seq": seq, "page": PAGES.get(page, page), "orientation": ORIENTS.get(orient, orient),
            "sd": bool(flags & 1), "speaker": bool(flags & 2), "mode": MODES.get(mode, mode),
        },
        data[32:],
    )


def send(line: str) -> None:
    with open(EVENTS, "ab") as f:
        f.write((line.rstrip("\n") + "\n").encode("ascii"))


def shot(path: str, scale: int) -> int:
    from PIL import Image

    info, pixels = read_frame()
    img = Image.frombytes("RGB", (info["w"], info["h"]), pixels, "raw", "BGR;16")
    if scale > 1:
        img = img.resize((info["w"] * scale, info["h"] * scale), Image.NEAREST)
    img.save(path)
    print(json.dumps(info) + f" -> {path} ({img.width}x{img.height})")
    return 0


def main() -> int:
    argv = sys.argv[1:]
    if not argv:
        print(__doc__)
        return 2
    cmd = argv[0]

    if cmd == "shot":
        return shot(argv[1] if len(argv) > 1 else str(HERE / "shot.png"), int(argv[2]) if len(argv) > 2 else 2)
    if cmd == "state":
        info, _ = read_frame()
        print(json.dumps(info))
        return 0
    if cmd == "click" and len(argv) == 3:
        x, y = int(argv[1]), int(argv[2])
        send(f"down {x} {y}")
        time.sleep(0.05)
        send("up")
        print(f"click {x} {y}")
        return 0
    if cmd == "drag" and len(argv) == 5:
        x1, y1, x2, y2 = (int(v) for v in argv[1:5])
        send(f"down {x1} {y1}")
        for i in range(1, 11):
            send(f"move {x1 + (x2 - x1) * i // 10} {y1 + (y2 - y1) * i // 10}")
            time.sleep(0.02)
        send("up")
        print(f"drag {x1},{y1} -> {x2},{y2}")
        return 0
    if cmd == "orient" and len(argv) == 2:
        send(f"orient {int(argv[1])}")
        print(f"orient {argv[1]}")
        return 0
    if cmd == "key" and len(argv) == 2:
        name = argv[1].lower()
        if name not in ("esc", "k0", "k1", "k2"):
            print("key name must be esc|k0|k1|k2")
            return 2
        send(f"key {name}")
        print(f"key {name}")
        return 0
    if cmd == "quit":
        send("quit")
        print("quit")
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
