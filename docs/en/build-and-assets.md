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

UI settings are not written to NVS. This partition table only covers IDF boot and a 4 MB application.

## Build and flash

The board's serial port is COM11 (the port recorded while a board was attached; this board is native USB-Serial/JTAG, not a UART bridge, and enumerates as one COM port when plugged into a computer). The chip's console goes out on UART0 by default (115200), with USB-Serial/JTAG as the second path (`CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=y` in `sdkconfig`), so the same log is visible on both the UART and USB lines. In an ESP-IDF 5.5.5 environment, from `00-build/box3_template`:

```powershell
idf.py --no-ccache build
idf.py --no-ccache -p COM11 flash monitor
```

> **When a board is available**: the material in this repository marked "on hardware / measured" comes in two batches — 2026-09-27…09-30 (a board was available then; the data on fonts, decode timings, the audio path and the display orientation was collected on those days) and 2026-10-07 (reflashed and ran one full power-on acceptance); "no dev board on this machine" in the two ticket documents at the root is the state on 2026-10-02 / 10-06, not a long-term conclusion. The newest build artifact in the workspace is `build/box3_template.bin` (1,291,216 B, mtime 2026-10-07 18:27). For the first flash, erase and reflash, entering download mode, failure recovery and the acceptance checklist, see [Flashing & acceptance](flashing-and-acceptance.md).

`main/idf_component.yml` pins LVGL to 9.2.0. Two RGB565 illustrations, four icon bitmaps, **two discs** and four transport icons are all embedded into the firmware by `components/ui/CMakeLists.txt`. `ui_start()` checks that both illustrations are 153600 bytes (320×240 and 240×320, 2 bytes per pixel), that all four menu icons are 13068 bytes (66×66 RGB565A8), that both discs are 52272 bytes (132×132) and that all four transport icons are 1728 bytes (24×24); a wrong size stops at the boot check. The two groups of assertions are separate: a missing `EMBED_FILES` entry or a changed edge length without re-running the script both show up at boot, rather than waiting until some page is half-drawn before it reads out of bounds. On this branch the menu only **shows** three tiles; `icon-settings` may stay out of the menu yet remain in `EMBED_FILES` and the boot size asserts — follow `ui_shell.c` / CMake.

## What to look for after flashing

The serial port can confirm the boot chain. Touch position and whether a page is clipped need the board in front of you.

When things are normal you see these log lines:

- `AW9523 configured`, touch reset released, backlight on.
- `SC7A20H ready, WHO_AM_I=0x11`. When the chip is absent it is `SC7A20H unavailable`, and the menu still comes up.
- `Menu ready`; the `orientation auto=` at the end of the same line reports **whether the accelerometer is online or offline** (`board_accel_ready()`, `ui_shell.c:290-291`), not the value of the auto-rotate switch — `ui_auto_rotate` is always `true` at boot (`ui_state.c:10`), so the switch state has to be read on Home (former Settings controls live there).
- After inserting a card, `SD catalog: N audio, N pictures, N videos, N texts` (`scan_card()`, called at `media.c:844`, logging at `media.c:262`) comes first, immediately followed by `SD card mounted` (`media.c:857`); on hardware on 2026-10-07 that was `11 audio, 2 pictures, 1 videos, 0 texts`. **The catalogue is logged before the mount**, so do not go looking for them in the intuitive order.
- When the speaker is fine, `ES8311 online` and `Speaker ready at 44100 Hz`.
- On rotation, `Orientation changed to ...`.

Worth checking on the board: on this branch all three icons open a page and come back; after settling on each of the four sides the picture and the touch agree, with no jitter back and forth near the boundaries; the gallery switches between Pics / Video / Text; auto-rotate and the accent colour on Home take effect immediately; the music page stays in its empty state when there is no card.

The following items still need to be added after the Audio page rearrangement (for coordinates see [UI](ui.md), `ui_audio.c`):

- The disc and the 148 px `lv_arc` around it are concentric (landscape: disc top-left at `(10,76)`; portrait: `(54,56)`), the ring's indicator arc follows the playback position, and it stays where it is when the total duration is 0.
- With no track the three transport buttons dim and disable, and **the icons themselves dim too** (LVGL does not pass `LV_STATE_DISABLED` down to child objects, so the code sets `opa` by hand at `ui_audio.c:284-288`).
- play and pause are two bitmaps, and the source is swapped with the playback state; hammering next track does not tear the track title.
- When the track title uses bitmap glyphs (Chinese/Japanese names) the status line is hidden in landscape; ASCII track titles use Montserrat and get an ellipsis automatically when too long.
- After the accent colour changes the disc switches to the bitmap with the cyan label (`ui_audio.c:120-123`), and the ring and the slider change colour at the same time.
- The volume slider can be dragged at both heights (10 px / 8 px in landscape and portrait), the percentage label follows, and the UI does not stall while dragging (the I²C write happens in the media task).
- The track title wraps and shrinks to fit a 154×32 (landscape) / 216×16 (portrait) box, without overflowing it or pressing onto the status line.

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

The four entry icons are iOS-style app tiles: a vertical gradient, a square with 22.37% corner radius (downsampled from 4× supersampling), a white
symbol, and one baked drop shadow. The symbols come from the rounded variant of Google Material Symbols (Apache-2.0); the colours are written in the
script's `TILES` table.

| File | Role |
| --- | --- |
| `assets/icons/source/{home,gallery,audio,settings}.png` | symbol source images (96×96, black with alpha) |
| `assets/icons/icon-{home,gallery,audio,settings}.rgb565a8` | tiles embedded in the firmware, 13068 bytes each (66×66) |
| `assets/icons/make_icons.py` | composition script: with no arguments it rewrites the bitmaps, `--check` verifies they are up to date, `--preview` pastes the four tiles back onto the real background for a preview image |

The 56×56 tile sits centred in a 66×66 canvas, and the 5 px left around it is where the drop shadow goes. On the firmware side the button is therefore
a pure touch area — no background, outline or shadow is drawn, and the tile on screen is itself the button (`ui_menu.c`). To change an icon, replace
`source/*.png` and run the script again; the edge length is recorded in `UI_ICON_EDGE` in `components/ui/src/ui_priv.h`, and the simulator's
`simulator/gen_assets.py` reads the same bitmaps, so rebuild both after a change.

The full attribution and licence text is in [assets/LICENSING.md](../../assets/LICENSING.md).

## Disc and transport icons

The centrepiece of the Audio page is a 132×132 vinyl disc plus four 24×24 transport icons, all **generated procedurally** by `assets/vinyl/make_vinyl.py`, pulling in no external assets and therefore carrying no third-party rights or attribution requirements. The reason for generating rather than downloading: dimensions have to be exact to the pixel (downloaded art needs rescaling and its transparent edges cut out) and the licence has to be confirmable as redistributable, and this script needs neither — it draws the grooves, the highlight, the centre label and the spindle hole with closed-form trigonometry, then averages over a 6× supersampling grid to get antialiased edges.

| File | Role |
| --- | --- |
| `assets/vinyl/disc-132.rgb565a8` | the disc, pink label (default accent colour), 52272 bytes |
| `assets/vinyl/disc-132-cyan.rgb565a8` | the same disc with a cyan label; used when the accent colour switches — the colour is baked into the bitmap, so both are needed |
| `assets/vinyl/transport-{prev,play,pause,next}.rgb565a8` | transport icons, 1728 bytes each |
| `assets/vinyl/make_vinyl.py` | generation script: with no arguments it rewrites the bitmaps, `--check` verifies byte for byte, `--preview` writes a preview image |
| `assets/vinyl/preview.png` | preview image (a script artifact, for visual inspection) |

The script's parameters are collected at the top of the file (groove spacing and luminance budget, highlight angle and gain, label radius ratio and so on), and it asserts "groove ripple ≤ ±8 grey levels, highlight lift ≤ 12 grey levels" — 16-bit colour is that coarse, and any larger change turns into steps. After a change, re-run the script and keep `UI_DISC_EDGE` / `UI_TRANSPORT_ICON_EDGE` in `ui_priv.h` and the simulator's `simulator/gen_assets.py` in sync.

On the simulator side the same bitmaps are written out as C arrays by `gen_assets.py` (`_binary_disc_132_rgb565a8_start` and so on), because it has no IDF `EMBED_FILES`.

## Datasheets

The PDFs for the board connections, display, touch, accelerometer, codec and amplifier live in the local workspace's `instruction/`, and are reference material that is not committed with this repository. The sampling parameters for the display orientation can also be compared against ALIENTEK's [SC7A20H example](https://wiki.alientek.com/docs/Boards/IoT/DNESP32S3B3/example-idf/sc7a20h/).
