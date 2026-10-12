# Camera

[中文](../摄像头.md) · **English**

[Back to overview](../../README.md) · [UI](ui.md) · [Board](board.md)

> **Status (2026-10-12):** This page records the **design contract** for the camera module (API, page, keys, save path, hardware). The `components/camera` HAL skeleton is landing (`camera.h` / stub / DVP stub, etc.); the UI preview page, UVC backend and host `host_camera` may still be merging in parallel. Until acceptance, treat the menu as the existing four entries. Behaviour follows this document and the design note. Source of truth: `/workspace/ESP32-BOX3-camera-design.md` beside the tree.

## Hardware path (summary)

The BOX-3 **main unit has no camera** and no DVP connector; BOX-3-SENSOR likewise has no camera. The official capture path is the **BOX-3-DOCK USB Type-A** port with a UVC camera up to 720P (ESP32-S3 USB-OTG host), **not** GC0308 / `esp32-camera`. Pins, caveats and the optional DVP stub are in [Board · Camera and DOCK](board.md#camera-and-dock).

Planned backends: `espressif/usb_host_uvc` (frames are usually MJPEG) plus `espressif/esp_new_jpeg` to RGB565 (or the in-tree tjpgd, which is slower). Licence conclusions are in [`assets/LICENSING.md`](../../assets/LICENSING.md).

## Page and navigation

| Item | Contract |
| --- | --- |
| Page id | `PAGE_CAMERA = 5` (existing ids 0..4 — menu / Home / Gallery / Audio / Settings — **stay stable**) |
| Main menu | Grows to **5** entries: Home, Gallery, Audio, Settings, Camera; landscape 3+2, portrait 2×3; new asset `assets/icon-camera.rgb565a8` (original, code-drawn art only) |
| Back | Tap the header to return to the menu (same as Audio) |
| Enter / leave | `camera_open()` on entering this page, `camera_close()` on leaving (shell visibility hooks) |

## Preview

- Full-screen preview: an LVGL timer (~33 ms) calls `camera_grab()` and feeds RGB565 into an `lv_canvas` or image dsc.
- Preview is always delivered at **320×240** (landscape full screen); portrait crops / rotates to **240×320**.
- Preview mode: `fit` (letterbox) and `fill` (cover-crop), cycled by a short K2 press.

## Status overlay

| Overlay | Meaning |
| --- | --- |
| No device | Text `No camera — connect UVC to DOCK` (`CAMERA_STATE_NO_DEVICE`, etc.) |
| Shot counter | Shows saved count / sequence hints |
| White flash | ~**150 ms** full-screen white flash on a successful capture |

## Keys

Long-press threshold matches the current shell (~400 ms). Within one poll, keys are still handled in the order K1 → K2 → K0.

| Key | Action |
| --- | --- |
| K0 short | Capture (`camera_capture_still` → media task saves asynchronously) |
| K0 long | Back to the main menu |
| K1 short | Toggle last-shot thumbnail review |
| K2 short | Cycle preview mode fit / fill |
| K1 / K2 long | Reserved |

The main menu itself remains touch-only: K0/K1/K2 do not navigate there (unchanged).

## Save path and Gallery

- Path: `/sdcard/DCIM/IMG_NNNN.JPG`. `NNNN` is the highest existing number on the card + 1; `DCIM` is added to the mkdir list at start.
- JPEG is passed through when the backend supplies native MJPEG; otherwise the target encodes RGB565 via esp_new_jpeg; the host may fall back to 24-bit BMP when no encoder is present.
- Save runs on the media task (async request + completion flag), never on the LVGL thread.
- Gallery Pics mode treats **DCIM** as a second picture root alongside the existing `PICTURE` directory.

## HAL contract (for implementers)

Target public header: `components/camera/include/camera.h`. Rules of thumb:

- `CAMERA_FRAME_W/H` = 320×240; double-buffered; `camera_grab` / `camera_release` must pair — never grab twice without a release.
- No LVGL inside the camera component; UI-thread calls must not block more than ~1 ms except `camera_capture_still`.
- States: `CLOSED` / `OPENING` / `STREAMING` / `NO_DEVICE` / `ERROR`.
- Backends: UVC by default (`CONFIG_BOX3_CAMERA_UVC`); optional DVP stub (off by default); `NONE` always returns no device. Host backends use `BX3_CAM` — see the [simulator README](../../simulator/README.md).

## Related code (once landed)

- `components/camera/` — HAL + UVC / DVP / stub
- `components/ui/src/ui_camera.c` — preview page
- `components/ui/src/ui_menu.c` — five-entry menu and icon
- `components/ui/src/ui_shell.c` — this page's key map and open/close
- `components/media/src/capture.c` — DCIM save
