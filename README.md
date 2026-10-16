# BOX3 Menu Firmware

**English** · [中文](README.zh-CN.md)

A rotatable menu for the ALIENTEK ESP32-S3-BOX3, built with ESP-IDF 5.5.5 and LVGL 9.2.0. It boots into a text-free icon menu; the five icons open Home, Gallery, Audio, Camera and Plans. Settings live on Home. The screen follows the SC7A20H gravity vector across landscape, portrait and their inverted poses. Home can provision Wi-Fi; Plans reads OpenCode Go usage.

| Audio | Main menu | Gallery |
| --- | --- | --- |
| ![Audio page](docs/images/audio-landscape.png) | ![Main menu](docs/images/menu-landscape.png) | ![Gallery page](docs/images/gallery-landscape.png) |

| Home | Plans |
| --- | --- |
| ![Home page](docs/images/home-landscape.png) | ![Plans page](docs/images/plans-landscape.png) |

Portrait (240×320):

| Main menu | Audio |
| --- | --- |
| ![Portrait main menu](docs/images/menu-portrait.png) | ![Portrait Audio](docs/images/audio-portrait.png) |

> Stills follow the current layout and use the firmware's own wallpaper, icons and campus illustration, scaled **2× nearest-neighbour**. The menu has five icons; Gallery is fullscreen; Home includes auto-rotate; Plans is OpenCode Go.

`main/main.c` starts the board, settings store, Wi-Fi, media task, plan monitor, then the UI: `board_init()`, `settings_store_init()`, `wifi_init()`, `media_start()`, `plan_monitor_start()`, `ui_start()`.

```mermaid
flowchart LR
  app["app_main"] --> board["board_init"]
  board --> set["settings_store_init"]
  set --> wifi["wifi_init"]
  wifi --> media["media_start"]
  media --> plan["plan_monitor_start"]
  plan --> ui["ui_start"]
```

## Documentation

This page is the first level: what the firmware does, which document to read next, how to build and flash. The second level is one handbook per area. **Every handbook exists in both languages** — the first link is English, the second is the Chinese original it was translated from.

| Level | Document | Covers |
| --- | --- | --- |
| 1 | This page · [中文](README.zh-CN.md) | Boot chain, document map, build and flash |
| 2 | [Framework](docs/en/framework.md) · [中文](docs/框架.md) | Layering, module ownership, interface contracts, steps for adding a feature block |
| 2 | [Board](docs/en/board.md) · [中文](docs/板级.md) | I²C, AW9523, pin map, power-up order |
| 2 | [Display & rotation](docs/en/display-and-rotation.md) · [中文](docs/显示与旋转.md) | ST7789, touch mapping, gravity direction |
| 2 | [UI](docs/en/ui.md) · [中文](docs/界面.md) | Layout and interaction of the menu and the feature pages, including Camera, Plans and Wi-Fi |
| 2 | [Media](docs/en/media.md) · [中文](docs/媒体.md) | SD layout, images, text, video, music, font pipeline (plus a review of past defects) |
| 2 | [Provisioning](docs/en/provisioning.md) · [中文](docs/配网.md) | On-device scan/password keyboard; Plans API-key QR portal |
| 2 | [Usage](docs/en/usage.md) · [中文](docs/用量.md) | OpenCode Go key and the Rolling / Weekly / Monthly windows |
| 2 | [Camera](docs/en/camera.md) · [中文](docs/摄像头.md) | GC0308 preview and still capture |
| 2 | [Components](docs/en/components.md) · [中文](docs/器件.md) | Datasheet digests: part numbers, buses and addresses, register and timing notes, how each maps to the firmware, gaps in the manuals |
| 2 | [Build & assets](docs/en/build-and-assets.md) · [中文](docs/构建与素材.md) | Chip configuration, partitions, embedded artwork, licensing, acceptance |
| 2 | [Flashing & acceptance](docs/en/flashing-and-acceptance.md) · [中文](docs/烧录与验收.md) | First flash / erase and reflash / failure recovery / power-on acceptance checklist and record template (verified on hardware 2026-10-07) |

Chip and board manuals live in the local workspace's `instruction/` directory. They are reference material and are not committed here; their key points are folded into [器件 — Components](docs/器件.md). ES7210 microphone input is available through the opt-in offline voice-control module; it is off by default. The GC0308 camera is opened by the media task when the Camera page is shown, not during `app_main`. The boot chain also starts the settings store, Wi-Fi and the plan monitor, on top of the display, touch, accelerometer, SD card and speaker.

## Build and flash

The board enumerates as COM11 (the port recorded while it was attached). From this directory, in a PowerShell session with ESP-IDF 5.5.5 active:

```powershell
idf.py --no-ccache build
idf.py --no-ccache -p COM11 flash monitor
```

LVGL is pinned in `main/idf_component.yml`. The two campus illustrations are already in `assets/`, so the build does not have to download them. The first build installs the LVGL component. For the target chip, the partitions and the log lines to look for after flashing, see [构建与素材 — Build & assets](docs/构建与素材.md); for the first flash, erase and reflash, and failure recovery, see [烧录与验收 — Flashing & acceptance](docs/烧录与验收.md).

Everything in this repository marked "on hardware" or "measured" was collected in two batches, 2026-09-27…09-30 and 2026-10-07, both with a board attached.

## License

The firmware's own source is **MIT** — see [`LICENSE`](LICENSE).

Two things are outside that grant and are documented separately in
[`assets/LICENSING.md`](assets/LICENSING.md):

- the third-party decoders and bitmap fonts bundled under `components/media/third_party/` — each keeps
  its own permissive licence (public domain or MIT-class, so all MIT-compatible);
- the artwork. The campus illustration is **CC BY 3.0 and carries an attribution requirement**, and the
  menu icons come from Apache-2.0 Material Symbols. The Audio page carries no bitmap artwork (v4 page);
  the vinyl disc and transport glyphs of the old CD-player page were deleted on 2026-10-11.

## Offline voice control

Home → Voice control enables four local Mandarin playback commands. Defaults off; see [setup, model flashing and validation limits](docs/en/voice-control.md).

## Phone control over Wi-Fi

Enable Home → Phone control, open the displayed HTTP address on your phone and enter the six-digit code. Works with a shared router or a phone hotspot that permits local client access. See [setup and validation limits](docs/en/mobile-control.md).

See the [resource lifecycle and ownership matrix (Chinese)](docs/资源生命周期.md) for on-demand allocation, cleanup, and shared services that remain active.
