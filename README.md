# BOX3 Menu Firmware

**English** · [中文](README.zh-CN.md)

**DSH completion reminders:** Pair [reminder-dsh](https://github.com/KeS1Ke/reminder-dsh) over a shared Wi-Fi or computer hotspot. Enable **Setting → Phone control → Address mode** on the board, then enter its address and six-digit code in DSH **Settings → Notifications → ESP32 Wi-Fi completion reminders**. Click **Pair and enable**, then **Send test reminder**. Completed main-session tasks show a Chinese title/excerpt and play a two-note chime. Enable a media module and nonzero media volume; no SD sound file is required. Re-pair after a board restart or Phone control reset. The existing pairing session is used by either computer or phone. Hardware display, Wi-Fi latency and speaker acceptance remain pending.

**2026-10-22 phone-control update:** QR auto-pairing, remote camera startup/stop, device navigation/media/settings/Wi-Fi/module controls, browser audio conversion and a desktop video converter are implemented. ESP-IDF 5.5.5 build and host tests passed; hardware acceptance is pending. See [phone control](docs/en/mobile-control.md).

A rotatable menu for the ALIENTEK ESP32-S3-BOX3, built with ESP-IDF 5.5.5 and LVGL 9.2.0. Seven tiles open **Setting, Gallery, Video, Audio, Camera, Plans and Modules**. The screen follows the SC7A20H gravity vector across landscape, portrait and their inverted poses.

## Current features

| Page | What it does |
| --- | --- |
| Setting | On-device Wi-Fi setup, rotation settings, opt-in voice control and phone pairing via **Scan QR** or **Address mode** |
| Gallery | Fullscreen SD pictures |
| Video | AVI/MJPEG with PCM16 or MP3 audio; K1/K2 volume, short K0 pauses/resumes, hold K0 + K1/K2 selects; adaptive audio buffering and late-frame skipping |
| Audio | SD music playback, track selection and volume control |
| Camera | GC0308 preview and still capture |
| Plans | OpenCode Go usage, with subscription keys configured from the paired phone |
| Modules | Module switches with a `Restart now` action; disabled tiles are hidden from the menu, and their boot steps are skipped after the next restart |

**Latest verification — 2026-10-19 (Modules build):** the four flash images were written to COM11 and verified; a normal boot reaches `Menu ready: modules=0x3f` and brings the ES8311 speaker up. A verification build with every module disabled logs `Wi-Fi skipped`, `Media skipped` and `Plan monitor skipped`, still reaches the menu and reports about 225 KiB more free PSRAM at `Menu ready`. The SD card did not mount during these captures (no card inserted). The Modules switches and `Restart now` still need on-device touch acceptance; video frame rate, audio continuity and A/V offset were not re-measured, and offline voice recognition remains under diagnosis. See [current state](STATE.md) and [media scheduling](docs/en/media.md).

## Earlier interface previews

These illustrations predate the current seven-tile menu and the Setting/QR updates; they are retained as earlier layout references, not screenshots of the current firmware.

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

> Illustrations use the firmware's artwork and are scaled **2× nearest-neighbour**. Current device screenshots have not yet been captured.

`main/main.c` reports startup resources, then starts the board, settings store, Wi-Fi, media, plan monitor, voice control, AI control, phone control, weather and UI. Wi-Fi, media, the plan monitor and weather are conditional on the saved module mask; every other step always runs. Weather follows the Setting module.

```mermaid
flowchart LR
  app["app_main"] --> guard["resource_guard_boot_report"]
  guard --> board["board_init"]
  board --> set["settings_store_init / settings_store_load"]
  set --> wifi["wifi_init — Setting or Plans"]
  wifi --> media["media_start — any media block"]
  media --> plan["plan_monitor_start — Plans"]
  plan --> voice["voice_control_init"]
  voice --> ai["ai_control_init"]
  ai --> remote["remote_control_init"]
  remote --> ui["ui_start"]
```

## Documentation

This page is the first level: what the firmware does, which document to read next, how to build and flash. The second level is one handbook per area. **Every handbook exists in both languages** — the first link is English, the second is the Chinese original it was translated from.

| Level | Document | Covers |
| --- | --- | --- |
| 1 | This page · [中文](README.zh-CN.md) | Boot chain, document map, build and flash |
| 2 | [Framework](docs/en/framework.md) · [中文](docs/框架.md) | Layering, module ownership, interface contracts, steps for adding a feature block |
| 2 | [Board](docs/en/board.md) · [中文](docs/板级.md) | I²C, AW9523, pin map, power-up order |
| 2 | [Display & rotation](docs/en/display-and-rotation.md) · [中文](docs/显示与旋转.md) | ST7789, touch mapping, gravity direction |
| 2 | [UI](docs/en/ui.md) · [中文](docs/界面.md) | Layout and interaction of the menu and the feature pages, including Camera, Plans, Modules and Wi-Fi |
| 2 | [Media](docs/en/media.md) · [中文](docs/媒体.md) | SD layout, images, text, video, music, font pipeline (plus a review of past defects) |
| 2 | [Provisioning](docs/en/provisioning.md) · [中文](docs/配网.md) | On-device scan/password keyboard; legacy key portal retired (410), keys live on the phone dashboard |
| 2 | [Phone control](docs/en/mobile-control.md) · [中文](docs/手机控制.md) | Pairing token and media/voice/camera commands; subscription keys (401/403/408/410 semantics, `/api/plans`) |
| 2 | [Usage](docs/en/usage.md) · [中文](docs/用量.md) | OpenCode Go Rolling / Weekly / Monthly windows; keys are configured on the phone |
| 2 | [Camera](docs/en/camera.md) · [中文](docs/摄像头.md) | GC0308 preview and still capture |
| 2 | [Components](docs/en/components.md) · [中文](docs/器件.md) | Datasheet digests: part numbers, buses and addresses, register and timing notes, how each maps to the firmware, gaps in the manuals |
| 2 | [Build & assets](docs/en/build-and-assets.md) · [中文](docs/构建与素材.md) | Chip configuration, partitions, embedded artwork, licensing, acceptance |
| 2 | [Flashing & acceptance](docs/en/flashing-and-acceptance.md) · [中文](docs/烧录与验收.md) | First flash / erase and reflash / failure recovery / power-on acceptance checklist and record template (verified on hardware 2026-10-07) |

Chip and board manuals live in the local workspace's `instruction/` directory. They are reference material and are not committed here; their key points are folded into [器件 — Components](docs/器件.md). ES7210 microphone input is available through the opt-in offline voice-control module; it is off by default. The GC0308 camera is opened by the media task when the Camera page is shown, not during `app_main`. The boot chain also starts the settings store; Wi-Fi, the media suite and the plan monitor are conditional on the saved module mask, while voice control and the phone-control HTTP service always start idle (SD, codec and speaker bring-up is part of the media step).

## Build and flash

The board enumerates as COM11 (the port recorded while it was attached). From this directory, in a PowerShell session with ESP-IDF 5.5.5 active:

```powershell
idf.py --no-ccache build
idf.py --no-ccache -p COM11 flash monitor
```

LVGL is pinned in `main/idf_component.yml`. The two campus illustrations are already in `assets/`, so the build does not have to download them. The first build installs the LVGL component. For the target chip, the partitions and the log lines to look for after flashing, see [构建与素材 — Build & assets](docs/构建与素材.md); for the first flash, erase and reflash, and failure recovery, see [烧录与验收 — Flashing & acceptance](docs/烧录与验收.md).

Hardware results are dated in the relevant handbook and [STATE.md](STATE.md). Build/flash success and startup checks do not establish playback quality or voice-recognition accuracy.

## License

The firmware's own source is **MIT** — see [`LICENSE`](LICENSE).

Two things are outside that grant and are documented separately in
[`assets/LICENSING.md`](assets/LICENSING.md):

- the third-party decoders and bitmap fonts bundled under `components/media/third_party/` — each keeps
  its own permissive licence (public domain or MIT-class, so all MIT-compatible);
- the artwork. The campus illustration is **CC BY 3.0 and carries an attribution requirement**, and most
  menu icons come from Apache-2.0 Material Symbols; the Video and Modules glyphs are drawn for this
  repository. The Audio page carries no bitmap artwork (v4 page); the vinyl disc and transport glyphs of
  the old CD-player page were deleted on 2026-10-11.

## Offline voice control

Setting → Voice control enables local Mandarin command recognition. It defaults off; recognition of all four playback commands still needs device acceptance. See [setup, model flashing and validation limits](docs/en/voice-control.md).

## Phone control over Wi-Fi

Enable Setting → Phone control and use **Scan QR** to pair automatically when the phone opens the scanned link. Alternatively, open the displayed HTTP address and enter the six-digit code. The QR carries the current code in a URL fragment, which the page removes before submitting the pairing request; it is hidden after pairing. Works with a shared router or a phone hotspot that permits local client access. See [setup and validation limits](docs/en/mobile-control.md).

See the [resource lifecycle and ownership matrix (Chinese)](docs/资源生命周期.md) for on-demand allocation, cleanup, and shared services that remain active.

## AI music voice control

User-configured AI/ASR services support on-demand board microphone input and local play/pause/track/volume control, with a text fallback and phone-readable results. The requested OpenCode Go text preset does not provide ASR, and its coding-agent use restrictions may require a different provider. See [setup and verification limits](docs/en/ai-voice-control.md) · [中文](docs/AI语音控制.md). Firmware and mocked tests pass; live providers and hardware remain unverified.

## Weather forecast

Setting → Weather and the paired phone display Amap live conditions and day/night forecasts. Configure your Web service Key and city adcode from the phone; no server is needed. Cached updates run every 30 minutes with manual refresh protection. See [setup and validation limits](docs/en/weather.md) · [中文](docs/天气预报.md).
