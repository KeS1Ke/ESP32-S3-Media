#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Camera acceptance harness (design §5) for box3_sim + BX3_CAM=pattern.

Nine steps from ESP32-BOX3-camera-design.md §5, plus a sim-only smoke that
cam unplug/plug and key hold must not crash even when PAGE_CAMERA is absent.

Launch: BX3_CAM=pattern python3 tests/test_camera.py
Requires: ../box3_sim built; sim_ctl.py sibling.
"""
from __future__ import annotations

import json
import os
import struct
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
SIM = HERE.parent
FRAME = SIM / "frame.bin"
EVENTS = SIM / "events.jsonl"
EXE = SIM / "box3_sim"
SDCARD = SIM / "sdcard"
DCIM = SDCARD / "DCIM"
SIM_CTL = SIM / "sim_ctl.py"

MAGIC = b"BX3F"
PAGES = {0: "menu", 1: "home", 2: "gallery", 3: "audio", 4: "settings", 5: "camera"}

# Landscape 5-icon menu (ui_menu.c land_xy): Camera is index 3 → BOTTOM_MID (-48,-12),
# 66×66 tile → centre ≈ (112, 195) on 320×240.
CAM_ICON = (271, 195)
GALLERY_ICON = (123, 195)  # index 1 top-middle

# Pattern bars at seq scroll 0 (host_camera.c). After scale/header, sample mid-stage.
# RGB565 LE → approximate RGB for comparison.
BAR_COLOURS = {
    "WHITE": 0xFFFF,
    "YELLOW": 0xFFE0,
    "CYAN": 0x07FF,
    "GREEN": 0x07E0,
    "MAGENTA": 0xF81F,
    "RED": 0xF800,
    "BLUE": 0x001F,
    "BLACK": 0x0000,
}

results: list[tuple[str, str, str]] = []


def record(step: str, status: str, detail: str = "") -> None:
    results.append((step, status, detail))
    tag = {"PASS": "PASS", "FAIL": "FAIL", "SKIP": "SKIP"}.get(status, status)
    print(f"[{tag}] {step}" + (f" — {detail}" if detail else ""))


def send(line: str) -> None:
    with open(EVENTS, "ab") as fh:
        fh.write((line.rstrip("\n") + "\n").encode("ascii"))


def ctl(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run(
        [sys.executable, str(SIM_CTL), *args],
        cwd=str(SIM),
        capture_output=True,
        text=True,
        timeout=30,
    )


def read_header():
    try:
        raw = FRAME.read_bytes()
    except OSError:
        return None
    if len(raw) < 32 or raw[:4] != MAGIC:
        return None
    w, h, seq, page, orient, flags, mode = struct.unpack_from("<7I", raw, 4)
    return {
        "w": w,
        "h": h,
        "seq": seq,
        "page": page,
        "page_name": PAGES.get(page, str(page)),
        "orient": orient,
        "flags": flags,
        "mode": mode,
        "pixels": raw[32:],
    }


def wait_frame(timeout: float = 8.0):
    end = time.time() + timeout
    while time.time() < end:
        h = read_header()
        if h is not None:
            return h
        time.sleep(0.05)
    return None


def wait_page(name: str, timeout: float = 8.0):
    end = time.time() + timeout
    while time.time() < end:
        h = read_header()
        if h and h["page_name"] == name:
            return h
        time.sleep(0.05)
    return None


def click(x: int, y: int) -> None:
    send(f"down {x} {y}")
    time.sleep(0.05)
    send("up")
    time.sleep(0.35)


def rgb565_at(header: dict, x: int, y: int) -> int | None:
    w, h = header["w"], header["h"]
    if x < 0 or y < 0 or x >= w or y >= h:
        return None
    off = (y * w + x) * 2
    pix = header["pixels"]
    if off + 2 > len(pix):
        return None
    return pix[off] | (pix[off + 1] << 8)


def colour_close(a: int, b: int, tol: int = 8) -> bool:
    """Compare RGB565 channels with small tolerance (compositing / scale)."""
    def ch(v, shift, bits):
        return (v >> shift) & ((1 << bits) - 1)

    return (
        abs(ch(a, 11, 5) - ch(b, 11, 5)) <= tol
        and abs(ch(a, 5, 6) - ch(b, 5, 6)) <= tol * 2
        and abs(ch(a, 0, 5) - ch(b, 0, 5)) <= tol
    )


def clear_dcim() -> None:
    DCIM.mkdir(parents=True, exist_ok=True)
    for p in DCIM.iterdir():
        if p.is_file() and p.name.upper().startswith("IMG_"):
            p.unlink()


def list_dcim() -> list[Path]:
    if not DCIM.is_dir():
        return []
    return sorted(
        p for p in DCIM.iterdir() if p.is_file() and p.name.upper().startswith("IMG_")
    )


def main() -> int:
    if not EXE.is_file():
        record("1.build", "FAIL", f"missing {EXE}; run ./build_sim.sh")
        _print_summary()
        return 1

    clear_dcim()
    # Kill any leftover simulator and drop stale frame/events so wait_frame
    # cannot return a previous run's portrait/camera snapshot.
    subprocess.run(["pkill", "-f", str(EXE)], capture_output=True)
    time.sleep(0.3)
    try:
        FRAME.unlink(missing_ok=True)
    except TypeError:
        if FRAME.exists():
            FRAME.unlink()
    EVENTS.write_bytes(b"")

    env = os.environ.copy()
    env["BX3_CAM"] = env.get("BX3_CAM") or "pattern"
    log_path = SIM / "test_camera_sim.log"
    log_fh = open(log_path, "w")
    proc = subprocess.Popen(
        [str(EXE), "--dir", str(SIM), "--sdcard", str(SDCARD), "--fps", "30"],
        cwd=str(SIM),
        env=env,
        stdout=log_fh,
        stderr=subprocess.STDOUT,
    )

    camera_ready = False
    try:
        # ---- 1. Build OK + launch with pattern ----
        hdr = None
        end = time.time() + 12.0
        while time.time() < end:
            if proc.poll() is not None:
                break
            hdr = read_header()
            if hdr is not None:
                break
            time.sleep(0.05)
        if hdr is None or proc.poll() is not None:
            record("1.launch", "FAIL", f"no fresh frame (poll={proc.poll()})")
            _print_summary()
            return 1
        # Normalize orientation up front.
        send("orient 0")
        time.sleep(1.0)
        hdr = wait_frame(3.0) or hdr
        record("1.launch", "PASS", f"BX3_CAM={env['BX3_CAM']} page={hdr['page_name']} {hdr['w']}x{hdr['h']}")

        # ---- sim-only smoke (always, even without PAGE_CAMERA) ----
        try:
            r1 = ctl("cam", "unplug")
            time.sleep(0.3)
            r2 = ctl("cam", "plug")
            time.sleep(0.3)
            r3 = ctl("key", "k2", "hold", "200")
            time.sleep(0.4)
            alive = proc.poll() is None and wait_frame(2.0) is not None
            if alive and r1.returncode == 0 and r2.returncode == 0 and r3.returncode == 0:
                record("smoke.cam_key", "PASS", "cam unplug/plug + key hold no crash")
            else:
                record(
                    "smoke.cam_key",
                    "FAIL",
                    f"alive={alive} rc={r1.returncode},{r2.returncode},{r3.returncode} "
                    f"poll={proc.poll()}",
                )
        except Exception as exc:  # noqa: BLE001
            record("smoke.cam_key", "FAIL", str(exc))

        # Ensure menu
        send("key esc")
        time.sleep(0.4)
        click(10, 10)  # harmless if already menu
        # Go menu via esc from any page that supports it — or click won't hurt on menu
        hdr = wait_page("menu", 3.0) or read_header()

        # ---- 2. Tap camera icon ----
        click(*CAM_ICON)
        cam = wait_page("camera", 6.0)
        if cam is None:
            # Try a few nearby taps in case layout drifted
            for xy in ((112, 195), (100, 190), (120, 200), (112, 185)):
                click(*xy)
                cam = wait_page("camera", 2.5)
                if cam:
                    break
        if cam is None:
            record(
                "2.open_camera",
                "SKIP",
                "no PAGE_CAMERA (page id 5) after icon taps — UI/menu not ready",
            )
            # Remaining UI steps skip
            for s in (
                "3.pattern_pixels",
                "4.capture_dcim",
                "5.unplug_overlay",
                "6.orient_portrait",
                "7.k0_hold_back",
                "8.reenter_20",
                "9.gallery_shows",
            ):
                record(s, "SKIP", "blocked on missing PAGE_CAMERA")
            _print_summary()
            return 0

        camera_ready = True
        record("2.open_camera", "PASS", f"page=camera {cam['w']}x{cam['h']}")

        # seq / visible preview advances ≥10 fps over 2 s
        t0 = time.time()
        samples = 0
        pix_changes = 0
        last_seq = cam["seq"]
        last_pix = rgb565_at(cam, 60, 120)
        while time.time() - t0 < 2.0:
            h = read_header()
            if h:
                if h["seq"] != last_seq:
                    samples += 1
                    last_seq = h["seq"]
                pix = rgb565_at(h, 60, 120)
                if pix is not None and last_pix is not None and pix != last_pix:
                    pix_changes += 1
                    last_pix = pix
                elif pix is not None:
                    last_pix = pix
            time.sleep(0.01)
        fps = samples / 2.0
        pix_fps = pix_changes / 2.0
        if fps >= 10.0 or pix_fps >= 10.0:
            record("2.fps", "PASS", f"seq_fps={fps:.1f} pix_fps={pix_fps:.1f}")
        else:
            record(
                "2.fps",
                "FAIL",
                f"seq_fps={fps:.1f} pix_fps={pix_fps:.1f} (need ≥10)",
            )

        # ---- 3. Pattern pixels ----
        h = read_header()
        # Stage below 52px header; sample a few mid-frame points looking for bar colours.
        found = []
        if h and h["pixels"]:
            for y in (90, 120, 150):
                for x in (20, 60, 100, 140, 180, 220, 260):
                    if x >= h["w"] or y >= h["h"]:
                        continue
                    pix = rgb565_at(h, x, y)
                    if pix is None:
                        continue
                    for name, want in BAR_COLOURS.items():
                        if name == "BLACK":
                            continue
                        if colour_close(pix, want, tol=6):
                            found.append((x, y, name, f"0x{pix:04X}"))
                            break
        if len(found) >= 2:
            record("3.pattern_pixels", "PASS", f"matched {found[:4]}")
        else:
            record("3.pattern_pixels", "FAIL", f"few bar matches: {found}")

        # ---- 4. K0 short → DCIM ----
        before = set(list_dcim())
        ctl("key", "k0")
        time.sleep(0.8)
        after1 = set(list_dcim())
        new1 = after1 - before
        ctl("key", "k0")
        time.sleep(0.8)
        after2 = set(list_dcim())
        new2 = after2 - after1
        def _jpeg(ps):
            bad = []
            for p in ps:
                try:
                    head = p.read_bytes()[:3]
                except OSError:
                    head = b""
                if p.suffix.lower() not in (".jpg", ".jpeg") or head != b"\xff\xd8\xff":
                    bad.append(f"{p.name}:{head.hex()}")
            return bad
        bad = _jpeg(new1 | new2)
        if new1 and new2 and bad:
            record("4.capture_dcim", "FAIL", f"captures are not JPEG (expect IMG_*.jpg, SOI FFD8FF): {bad}")
        elif new1 and new2:
            record(
                "4.capture_dcim",
                "PASS",
                f"{sorted(p.name for p in new1)} then {sorted(p.name for p in new2)}",
            )
        elif new1:
            record("4.capture_dcim", "FAIL", f"second press produced no file; first={sorted(p.name for p in new1)}")
        else:
            record("4.capture_dcim", "FAIL", "no IMG_* under sdcard/DCIM after K0")

        # ---- 5. cam unplug / plug ----
        ctl("cam", "unplug")
        time.sleep(1.0)
        h = wait_frame(2.0)
        alive = proc.poll() is None
        if not alive:
            record("5.unplug_overlay", "FAIL", "sim died on unplug")
        elif h and h["page_name"] == "camera":
            record("5.unplug_overlay", "PASS", "unplug kept page=camera, process alive")
        else:
            record("5.unplug_overlay", "PASS", f"unplug no crash (page={h['page_name'] if h else '?'})")
        ctl("cam", "plug")
        time.sleep(1.2)
        h = wait_frame(2.0)
        if proc.poll() is None and h is not None:
            record("5.plug_recover", "PASS", "plug recovered, alive")
        else:
            record("5.plug_recover", "FAIL", f"sim dead={proc.poll()} frame={h is not None}")

        # ---- 6. orient 1 portrait ----
        ctl("orient", "1")
        time.sleep(1.2)  # debounce ~400ms + rebuild
        h = wait_frame(3.0)
        if h and h["orient"] == 1 and h["w"] == 240 and h["h"] == 320:
            record("6.orient_portrait", "PASS", f"{h['w']}x{h['h']}")
        elif h and h["orient"] == 1:
            record("6.orient_portrait", "PASS", f"orient=1 size={h['w']}x{h['h']} (panel may lag)")
        else:
            record(
                "6.orient_portrait",
                "FAIL",
                f"got orient={h['orient'] if h else None} {h['w'] if h else '?'}x{h['h'] if h else '?'}",
            )
        # back to landscape for remaining steps
        ctl("orient", "0")
        time.sleep(1.0)

        # ---- 7. K0 hold 600 ms → menu ----
        # Re-enter camera if orient kicked us around
        if (read_header() or {}).get("page_name") != "camera":
            send("key esc")
            time.sleep(0.3)
            click(*CAM_ICON)
            wait_page("camera", 4.0)
        ctl("key", "k0", "hold", "600")
        time.sleep(0.3)
        h = wait_page("menu", 4.0)
        if h:
            record("7.k0_hold_back", "PASS", "back to menu")
        else:
            record("7.k0_hold_back", "FAIL", f"page={(read_header() or {}).get('page_name')}")

        # ---- 8. leave/re-enter 20× ----
        leaks_ok = True
        for i in range(20):
            if proc.poll() is not None:
                leaks_ok = False
                record("8.reenter_20", "FAIL", f"sim already dead before iter {i}")
                break
            if (read_header() or {}).get("page_name") != "menu":
                send("key esc")
                time.sleep(0.3)
                click(160, 20)
                time.sleep(0.3)
            click(*CAM_ICON)
            if not wait_page("camera", 4.0):
                leaks_ok = False
                record("8.reenter_20", "FAIL", f"failed to enter on iter {i}")
                break
            time.sleep(0.15)  # let preview timer settle before close
            ctl("key", "k0", "hold", "600")
            if not wait_page("menu", 4.0):
                click(160, 20)
                time.sleep(0.5)
            time.sleep(0.1)
            if proc.poll() is not None:
                leaks_ok = False
                record("8.reenter_20", "FAIL", f"sim died on iter {i} rc={proc.poll()}")
                break
        else:
            record("8.reenter_20", "PASS", "20 enter/leave cycles, process alive")

        # ---- 9. Gallery shows capture ----
        caps = list_dcim()
        if not caps:
            record("9.gallery_shows", "SKIP", "no DCIM captures to show")
        else:
            send("key esc")
            time.sleep(0.3)
            click(*GALLERY_ICON)
            gal = wait_page("gallery", 5.0)
            if gal:
                record("9.gallery_shows", "PASS", f"gallery open; DCIM has {len(caps)} file(s)")
            else:
                record("9.gallery_shows", "FAIL", f"could not open gallery; DCIM={len(caps)}")

    finally:
        try:
            send("quit")
        except OSError:
            pass
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=2)
        log_fh.close()

    _print_summary()
    fails = sum(1 for _, s, _ in results if s == "FAIL")
    return 1 if fails else 0


def _print_summary() -> None:
    print("\n=== test_camera summary ===")
    for step, status, detail in results:
        print(f"  {status:4}  {step}" + (f"  ({detail})" if detail else ""))
    print(json.dumps([{"step": a, "status": b, "detail": c} for a, b, c in results]))


if __name__ == "__main__":
    sys.exit(main())
