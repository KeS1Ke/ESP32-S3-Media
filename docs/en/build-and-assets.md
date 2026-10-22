# Build & assets

[中文](../构建与素材.md) · **English**

[Back to overview](../../README.md)

## Goals

`sdkconfig.defaults` selects the ESP32-S3, 240 MHz clock, 16 MB flash, 80 MHz octal PSRAM, and hands PSRAM to `malloc`. Main task stack 8192 bytes. LVGL colour depth 16, with Montserrat 32 enabled. FAT uses long file names on the heap, the UTF-8 API, code page 437.

`MINIMAL_BUILD` is enabled in the project's `CMakeLists.txt`. The application partition is given by `partitions.csv`:

| Name | Type | Offset | Size |
| --- | --- | --- | --- |
| nvs | data / nvs | `0x9000` | `0x6000` |
| phy_init | data / phy | `0xf000` | `0x1000` |
| factory | app / factory | `0x10000` | `0x400000` |
| model | data / spiffs | `0x410000` | `0x600000` |

Auto-rotate, accent and the module mask are stored in NVS `box3_set` (keys `rot`, `acc`, `mods`). The model partition holds the ESP-SR speech model: 6 MiB at `0x410000`.

## Build and flash

The board's serial port is COM11 (the port recorded while a board was attached; this board is native USB-Serial/JTAG, not a UART bridge, and enumerates as one COM port when plugged into a computer). The chip's console goes out on UART0 by default (115200), with USB-Serial/JTAG as the second path (`CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=y` in `sdkconfig`), so the same log is visible on both the UART and USB lines. In an ESP-IDF 5.5.5 environment, from `00-build/box3_template`:

```powershell
idf.py --no-ccache build
idf.py --no-ccache -p COM11 flash monitor
```

> **When a board is available**: the material in this repository marked "on hardware / measured" comes in two batches — 2026-09-27…09-30 (a board was available then; the data on fonts, decode timings, the audio path and the display orientation was collected on those days) and 2026-10-07 (reflashed and ran one full power-on acceptance); "no dev board on this machine" in the two ticket documents at the root is the state on 2026-10-02 / 10-06, not a long-term conclusion. The newest build artifact in the workspace is `build/box3_template.bin` (2,907,728 B, `0x2c5e50`, mtime 2026-10-20 23:06); it has not been flashed. For the first flash, erase and reflash, entering download mode, failure recovery and the acceptance checklist, see [Flashing & acceptance](flashing-and-acceptance.md).

`main/idf_component.yml` pins LVGL to 9.2.0. `components/ui/CMakeLists.txt` embeds two menu backgrounds (`menu-bg-*`), two Gallery placeholders (`school-*`), and seven menu icons (settings, gallery, video, audio, camera, plans, modules). `ui_start()` checks that the four 320×240 / 240×320 RGB565 illustrations are 153600 bytes, and that those same seven icons are 13068 bytes each (66×66 RGB565A8). `icon-home.rgb565a8` and `source/home.png` stay in the repository but are neither embedded nor boot-checked. A wrong size stops at boot.

## What to look for after flashing

The serial port can confirm the boot chain. Touch position and whether a page is clipped need the board in front of you.

When things are normal you see these log lines:

- `AW9523 configured`, touch reset released, backlight on.
- `SC7A20H ready, WHO_AM_I=0x11`. When the chip is absent it is `SC7A20H unavailable`, and the menu still comes up.
- `Menu ready`; the `orientation auto=` at the end of the same line reports **whether the accelerometer is online or offline** (`board_accel_ready()`), not the value of the auto-rotate switch. The switch and the accent are loaded from NVS `box3_set` and shown on Home.
- After inserting a card, `SD catalog: N audio, N pictures, N videos, N texts` (`scan_card()` at `media.c:1166`, logging at `media.c:295`) appears in the log **before** `SD card mounted` (`media.c:1174`). The actual mount (`board_sd_mount()`, `media.c:1145`) happens first; only the message is printed later, so do not read the log order as the order of operations. On hardware on 2026-10-07 that was `11 audio, 2 pictures, 1 videos, 0 texts`.
- When the speaker is fine, `ES8311 online` and `Speaker ready at 44100 Hz`.
- On rotation, `Orientation changed to ...`.

Worth checking on the board: the seven menu icons (Setting, Gallery, Video, Audio, Camera, Plans, Modules) each open a page and come back; the Modules switches, hint and `Restart now` work and the settings survive the restart; after settling on each of the four sides the picture and the touch agree, with no jitter back and forth near the boundaries; the gallery steps with K1/K2 and zooms on a long press (**the Gallery has no Video mode and text has no entry**, see `docs/adr/0001-v4-ui-supersedes-cd-player.md`); the Video page selects files, plays sound, and pauses and resumes; auto-rotate and the accent on Home take effect immediately and survive the next boot; the music page stays in its empty state when there is no card.

Worth checking on the Audio page (the v4 slim page; for coordinates see [UI](ui.md), code `ui_audio.c`):

- The 3 px progress bar at the top spans the content width, follows the playback position, and stays where it is when the total duration is 0.
- The track title is a 16 px black bitmap line whose blank pixels are transparent; a long name scrolls from the start to the end and jumps back, and with no track the status line is shown instead.
- Playback is all on the physical keys: K0 play/pause, K1 previous track, K2 next track, one action per press and no long-press actions.
- The volume slider can be dragged and the percentage label follows, and the UI does not stall while dragging (the I²C write happens in the media task).
- The title line does not overflow its box or press onto the status line; hammering next track does not tear the title or shear it against the pixels.
- After the accent colour changes the progress bar, the slider and the buttons change colour together.
- There is no wrap-and-shrink path left for the title: it is always the one 16 px line, and a name that does not fit scrolls.

## Menu wallpaper and gallery placeholder

The main-menu fullscreen background uses the commander-supplied wallpaper (`menu-bg-*`). The Gallery placeholder still uses Anime School Background by Homunculus ([CC BY 3.0](https://creativecommons.org/licenses/by/3.0/)).

| File | Role |
| --- | --- |
| `assets/source/menu-bg.png` | menu wallpaper source (user-supplied, authorized for this repository) |
| `assets/menu-bg-320x240.rgb565` | landscape main-menu background |
| `assets/menu-bg-240x320.rgb565` | portrait main-menu background |
| `assets/source/school.png` | gallery placeholder source (Homunculus, CC BY 3.0) |
| `assets/school-320x240.rgb565` | landscape gallery placeholder |
| `assets/school-240x320.rgb565` | portrait gallery placeholder |

## Menu icons

The menu icons are iOS-style app tiles: a vertical gradient, a square with 22.37% corner radius (downsampled from 4× supersampling), a white
symbol, and one baked drop shadow. Apart from the `video` and `modules` glyphs, the symbols come from the rounded variant of Google Material
Symbols (Apache-2.0); those two glyphs are drawn for this repository. `modules` is a white three-slider (“tune”) glyph on a green gradient
tile. The colours are written in the script's `TILES` table. With all modules enabled the menu draws all seven: settings, gallery, video,
audio, camera, plans and modules; disabled modules are not shown, while the Modules tile is always shown and sorted last (`ui_menu.c:103-114`).

| File | Role |
| --- | --- |
| `assets/icons/source/{home,gallery,video,audio,camera,settings,plans,modules}.png` | symbol source images (mostly 96×96, `camera.png` is 256×256; alpha-only); `modules.png` is a 96×96 RGBA white three-slider glyph drawn for this repository |
| `assets/icons/icon-{home,gallery,video,audio,camera,settings,plans,modules}.rgb565a8` | tiles, 13068 bytes each (66×66); all but `home` are embedded in the firmware |
| `assets/icons/make_icons.py` | composition script: with no arguments it rewrites the bitmaps, `--check` verifies they are up to date, `--preview` pastes the tiles back onto the real background for a preview image |

The 56×56 tile sits centred in a 66×66 canvas, and the 5 px left around it is where the drop shadow goes. On the firmware side the button is therefore
a pure touch area — no background, outline or shadow is drawn, and the tile on screen is itself the button (`ui_menu.c`). To change an icon, replace
`source/*.png` and run the script again; the edge length is recorded in `UI_ICON_EDGE` in `components/ui/src/ui_priv.h`; rebuild the firmware after a change.

The full attribution and licence text is in [assets/LICENSING.md](../../assets/LICENSING.md).

## Removed: disc and transport icons

`assets/vinyl/` — the two 132×132 discs and four 24×24 transport icons generated by `make_vinyl.py`, plus `preview.png`, about 175 KB in total — used to be embedded in the firmware by the CD-player generation of the Audio page. The v4 slim page has no disc and no transport buttons (playback is on K0/K1/K2), those bitmaps had no reader left once it shipped, and they were **deleted from the repository on 2026-10-11** (see the appended decision in `docs/adr/0001-v4-ui-supersedes-cd-player.md`). They never contained third-party material — the script drew them itself with closed-form trigonometry — so no licence or attribution obligation is left behind, and the matching section has been removed from `assets/LICENSING*.md` as well.

To bring the CD-player look back, the script and the bitmaps can be recovered from git history: `git show 5d12be6:assets/vinyl/make_vinyl.py`, `git show 5d12be6:assets/vinyl/disc-132.rgb565a8`, and so on.

The host simulator was removed in `8a9f1cb`; its asset generator and build commands are available only in git history.

## Datasheets

The PDFs for the board connections, display, touch, accelerometer, codec and amplifier live in the local workspace's `instruction/`, and are reference material that is not committed with this repository. The sampling parameters for the display orientation can also be compared against ALIENTEK's [SC7A20H example](https://wiki.alientek.com/docs/Boards/IoT/DNESP32S3B3/example-idf/sc7a20h/).

## esp-sr paths containing spaces

esp-sr 2.0.1 emits raw `-L <path>` link items. The project root `CMakeLists.txt` converts these to CMake link directories after component registration, so paths containing spaces are quoted correctly. Do not patch `managed_components`; reinstalling the dependency retains this project-side fix.
