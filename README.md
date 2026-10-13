# BOX3 Menu Firmware

**English** · [中文](README.zh-CN.md)

A rotatable menu for the ALIENTEK ESP32-S3-BOX3, built with ESP-IDF 5.5.5 and LVGL 9.2.0. It boots into a text-free icon menu; the five icons open Home, Gallery, Audio, Camera and Settings (live preview from the on-board GC0308, capture to `/sdcard/DCIM`; not yet accepted on real hardware — see [Camera](docs/en/camera.md)). The screen follows the SC7A20H gravity vector across landscape, portrait and their inverted poses.

| Audio (CD-player page) | Main menu | Gallery |
| --- | --- | --- |
| ![Audio page](docs/images/audio-landscape.png) | ![Main menu](docs/images/menu-landscape.png) | ![Gallery page](docs/images/gallery-landscape.png) |

| Home | Settings |
| --- | --- |
| ![Home page](docs/images/home-landscape.png) | ![Settings page](docs/images/settings-landscape.png) |

Portrait (240×320 — the disc sits on top, the metadata below it):

| Main menu | Audio |
| --- | --- |
| ![Portrait main menu](docs/images/menu-portrait.png) | ![Portrait Audio](docs/images/audio-portrait.png) |

> The screenshots come from the host simulator (`simulator/`), which compiles the **real** `components/ui` and the real decoders, replacing only the board layer, the SD card and the audio output — so the picture matches the device. Originals are 320×240 and 240×320; what you see here is **2× nearest-neighbour** scaling, with no interpolated pixels.

`main/main.c` only starts things up: `board_init()`, `media_start()`, `ui_start()`.

```mermaid
flowchart LR
  app["app_main"] --> board["board: I2C, AW9523, LCD"]
  board --> media["media task: SD, decode, speaker"]
  media --> ui["lvgl task: pages, touch, rotation"]
```

## Documentation

This page is the first level: what the firmware does, which document to read next, how to build and flash. The second level is one handbook per area. **Every handbook exists in both languages** — the first link is English, the second is the Chinese original it was translated from.

| Level | Document | Covers |
| --- | --- | --- |
| 1 | This page · [中文](README.zh-CN.md) | Boot chain, document map, build and flash |
| 2 | [Framework](docs/en/framework.md) · [中文](docs/框架.md) | Layering, module ownership, interface contracts, steps for adding a feature block |
| 2 | [Board](docs/en/board.md) · [中文](docs/板级.md) | I²C, AW9523, pin map, power-up order |
| 2 | [Display & rotation](docs/en/display-and-rotation.md) · [中文](docs/显示与旋转.md) | ST7789, touch mapping, gravity direction |
| 2 | [UI](docs/en/ui.md) · [中文](docs/界面.md) | Layout and interaction of the menu and the five pages |
| 2 | [Camera](docs/en/camera.md) · [中文](docs/摄像头.md) | On-board GC0308 (DVP) preview, orientation toggles, keys, JPEG capture to DCIM, pending hardware checks |
| 2 | [Media](docs/en/media.md) · [中文](docs/媒体.md) | SD layout, images, text, video, music, font pipeline (plus a review of past defects) |
| 2 | [Components](docs/en/components.md) · [中文](docs/器件.md) | Datasheet digests: part numbers, buses and addresses, register and timing notes, how each maps to the firmware, gaps in the manuals |
| 2 | [Build & assets](docs/en/build-and-assets.md) · [中文](docs/构建与素材.md) | Chip configuration, partitions, embedded artwork, licensing, acceptance |
| 2 | [Wi-Fi provisioning](docs/en/provisioning.md) · [中文](docs/配网.md) | SoftAP + captive-portal web setup, keys, security, simulator commands |
| 2 | [Flashing & acceptance](docs/en/flashing-and-acceptance.md) · [中文](docs/烧录与验收.md) | First flash / erase and reflash / failure recovery / power-on acceptance checklist and record template (verified on hardware 2026-10-07) |

Chip and board manuals live in the local workspace's `instruction/` directory. They are reference material and are not committed here; their key points are folded into [器件 — Components](docs/器件.md). That includes the GC0308 camera on socket J8, now driven through `espressif/esp32-camera` (see [Camera](docs/en/camera.md) and [Board · On-board camera GC0308 (J8)](docs/en/board.md#on-board-camera-gc0308-j8)), and the ES7210 microphone, which is not in the boot chain. The chain covers the display, touch, accelerometer, camera, SD card and speaker.

## Build and flash

The board enumerates as COM11 (the port recorded while it was attached). From this directory, in a PowerShell session with ESP-IDF 5.5.5 active:

```powershell
idf.py --no-ccache build
idf.py --no-ccache -p COM11 flash monitor
```

LVGL is pinned in `main/idf_component.yml`. The two campus illustrations are already in `assets/`, so the build does not have to download them. The first build installs the LVGL component. For the target chip, the partitions and the log lines to look for after flashing, see [构建与素材 — Build & assets](docs/构建与素材.md); for the first flash, erase and reflash, and failure recovery, see [烧录与验收 — Flashing & acceptance](docs/烧录与验收.md).

Everything in this repository marked "on hardware" or "measured" was collected in two batches, 2026-09-27…09-30 and 2026-10-07, both with a board attached.

## Run it without hardware

[`simulator/`](simulator/README.md) builds the same UI for the host: it compiles the **real**
`components/ui` and the real picture/text/audio decoders, replacing only the board layer, the SD
card and the audio output. It renders into a 320×240 window served over HTTP — the screenshots above
were produced that way.

```powershell
cd simulator
python gen_assets.py            # bitmaps -> host_assets.c
python seed_sdcard.py           # build a virtual SD card
cmd /c build_sim.bat            # MSVC; first run ~3 minutes, then seconds
python web\sim_server.py --port 8731
```

`simulator/README.md` is explicit about what it can and cannot verify — media-task concurrency,
AVI playback, SD/FatFS and I²C/SPI timing are on the "cannot" list, those need the board. Its build
outputs and the sample SD card are gitignored (the sample music is not ours to redistribute).

## License

The firmware's own source is **MIT** — see [`LICENSE`](LICENSE).

Two things are outside that grant and are documented separately in
[`assets/LICENSING.md`](assets/LICENSING.md):

- the third-party decoders and bitmap fonts bundled under `components/media/third_party/` — each keeps
  its own permissive licence (public domain or MIT-class, so all MIT-compatible);
- the artwork. The campus illustration is **CC BY 3.0 and carries an attribution requirement**, while
  the menu icons (Apache-2.0 Material Symbols) and the vinyl disc are produced by scripts under
  `assets/`.

The camera component also pulls `espressif/esp32-camera` (Apache-2.0) from the ESP Component Registry, and
the simulator vendors `stb_image_write.h` (public domain or MIT); both are recorded in the same file.


## Integrated module contracts / 集成接口

Settings are part of Home. Menu: Home/Gallery/Audio/Camera/Plans; Wi-Fi is entered from Home or Usage Set key. Camera=5, Wi-Fi=6, Plans=7, Usage=8; old ids 0..4 remain stable. Camera/media, Wi-Fi/settings and plan-monitor I/O run on background owners. UI only posts commands and reads snapshots. Current usage/key workflow and verification: [中文](docs/用量.md) / [English](docs/en/usage.md).
