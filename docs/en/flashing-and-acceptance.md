# Flashing & acceptance

[中文](../烧录与验收.md) · **English**

[Back to overview](../../README.md)

How to get the firmware onto the board, and how to tell afterwards that it is good. For what the build produces see [Build & assets](build-and-assets.md);
for why the drivers are written the way they are see [Board layer](board.md) and [Components](components.md).

## Prerequisites

| Item | Value |
| --- | --- |
| Dev board | ALIENTEK ATK_DNESP32S3B3 (ESP32-S3R8, 16 MB flash + 8 MB octal PSRAM) |
| Serial port | on-board native **USB-Serial/JTAG** (not a UART bridge), enumerates as `COM11` |
| ESP-IDF | 5.5.5, installed at `D:\ESP-IDF\Espressif\frameworks\esp-idf-v5.5.5` |
| Project directory | `00-build/box3_template` |

Activate the environment. The entry point that the IDF installer provides is recommended, since it resolves the correct Python environment from `esp_idf.json` on its own:

```powershell
& 'D:\ESP-IDF\Espressif\Initialize-Idf.ps1' -IdfId esp-idf-0ad951260a3f4450e1e03772f47aa0f1
```

You can also export the script that ships with the framework directly, but the **Python virtual environment must be given explicitly**: this machine has
`idf5.5_py3.11_env` installed, while `export.ps1` looks for `idf5.5_py3.13_env` by default, and without it the script exits with
`ESP-IDF Python virtual environment ... not found`.

```powershell
$env:IDF_PYTHON_ENV_PATH = 'D:\ESP-IDF\Espressif\python_env\idf5.5_py3.11_env'
& 'D:\ESP-IDF\Espressif\frameworks\esp-idf-v5.5.5\export.ps1'
```

After either way of activating, `idf.py` should resolve (the installer also puts an `idf.py.exe` wrapper under `tools\idf-exe\`).

The console is `UART0 primary + USB-Serial/JTAG secondary` (`CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=y` in `sdkconfig`), so with the USB plugged in the log is visible on both at once.

## Build

```powershell
cd 00-build\box3_template
idf.py build
```

The first build downloads LVGL 9.2.0 (pinned in `main/idf_component.yml`). The outputs are in `build/`:

| File | Offset | Notes |
| --- | --- | --- |
| `bootloader/bootloader.bin` | `0x0` | second-stage bootloader |
| `partition_table/partition-table.bin` | `0x8000` | see the partition table in [Build & assets](build-and-assets.md) |
| `box3_template.bin` | `0x10000` | application |

At the end of the build a size check is printed, for example `<0x……> bytes ... <n>% free`. The application partition is 4 MB, so there is margin.

`idf.py --no-ccache build` turns off the ccache compiler cache; with ccache enabled on this machine the build also works.

## Flashing

Flash all four segments together, including the speech model, so the bootloader, partition table, application and model match:

```powershell
python -m esptool --chip esp32s3 -p COM11 -b 460800 `
  --before default_reset --after hard_reset `
  write_flash --flash_mode dio --flash_size 16MB --flash_freq 80m `
  0x0   build\bootloader\bootloader.bin `
  0x8000 build\partition_table\partition-table.bin `
  0x10000 build\box3_template.bin `
  0x410000 build\srmodels\srmodels.bin
```

From inside the `build` directory you can also use the argument file IDF generates — equivalent, and shorter:

```powershell
python -m esptool --chip esp32s3 -p COM11 -b 460800 `
  --before default_reset --after hard_reset write_flash "@flash_args"
```

The board's USB is native USB-Serial/JTAG, and `--before default_reset` enters download mode by pulling GPIO0/EN over DTR/RTS (DTR to GPIO0, RTS to EN), with **no button presses needed**; both connections this time entered it automatically. When flashing finishes, esptool printing `Hash of data verified.` means every segment passed verification.

### Erase and reflash

After the partition table has changed, or when NVS has been left in a suspicious state, erase the whole chip first and then flash:

```powershell
python -m esptool --chip esp32s3 -p COM11 erase_flash
```

A full erase wipes NVS and the PHY calibration data along with everything else, so **all four segments** must then be reflashed; flashing only the application is not enough.
For the current partition table see [Build & assets](build-and-assets.md); ordinary code changes do not need an erase.

### Application only

When only code under `components/` has changed and the partition table is untouched:

```powershell
python -m esptool --chip esp32s3 -p COM11 -b 460800 `
  --before default_reset --after hard_reset `
  write_flash --flash_mode dio --flash_size 16MB --flash_freq 80m `
  0x10000 build\box3_template.bin `
  0x410000 build\srmodels\srmodels.bin
```

## When the board will not connect

Try these in order of increasing cost:

1. Try a different `-b` baud rate (such as `115200`). On native USB-Serial/JTAG the baud rate has no effect on the USB transfer,
   but it still affects the interaction between the ROM and the stub.
2. `--before no_reset`: reset the board by hand first, then run the command immediately.
3. `--after no_reset`: flash without resetting, so that the USB re-enumeration after a reset cannot make the host drop the port.
4. See whether `python -m esptool --chip esp32s3 -p COM11 flash_id` can read `BY25Q128ES`
   (16 MB, `0xC8` manufacturer code). If it reads, the link is fine and the problem is the application image, not the connection.
5. An application-level crash or a reboot loop **does not affect** the ROM bootloader — it lives in mask ROM and runs before the application,
   so `default_reset` can still pull the board into download mode for a reflash.
6. A genuine "brick" (the bootloader area written badly) needs download mode entered by hand. The schematic has four on-board buttons `SW1~SW4`
   ([Components](components.md)), but the firmware does not use them, and the pairing of buttons to AW9523 pins has three mutually
   inconsistent accounts in the available material (item b4 in [Components](components.md)). **Operations such as "hold BOOT then press RESET"
   have not been verified in this workspace**; if such an operation is needed, confirm it against the board silkscreen and then add it to this section.

## Power-on acceptance checklist

Two categories: what the serial log can decide (no screen needed), and what needs hands on the board.

### A. Decidable over serial

After flashing, reset and capture the log at `115200`; when things are normal these appear in order:

| Log | Meaning |
| --- | --- |
| `Found 8MB PSRAM device` / `Speed: 80MHz` | octal PSRAM comes up |
| `cpu freq: 240000000 Hz` | clock frequency correct |
| `AW9523 configured; CHSC5432 reset released and LCD backlight enabled` | expander, touch reset, backlight |
| `SC7A20H ready, WHO_AM_I=0x11` | accelerometer is on the bus (when absent it is `unavailable`, and the menu still comes up) |
| `Menu ready: modules=0x3f; touch CHSC5432 at 0x2E; orientation auto=on` | UI comes up (`modules=0x%02x` prints the saved module mask in effect — `0x3f` with all six modules on), touch controller answers, and `orientation auto=on/off` reports whether the accelerometer is online, not the auto-rotate switch |
| `Free PSRAM heap: <n> bytes` | PSRAM has been handed to `malloc` |
| `ES8311 online, id 83 11` | codec answers after a power-on cold reset |
| `Speaker ready at 44100 Hz (371 ms output buffer)` | audio output ready |
| `SD catalog: N audio, N pictures, N videos, N texts` + `SD card mounted` | card mounted and the catalog built |
| `title "<name>": <n> px wide` | the Audio title line was prepared; `<n>` is its natural width, and the line scrolls when it is wider than the box |

When the saved mask disables modules, the matching boot steps never run and each prints one line instead: `Wi-Fi skipped: Setting and Plans are disabled`, `Media skipped: Gallery, Video, Audio and Camera are disabled` or `Plan monitor skipped: Plans is disabled`. The other rows still appear, except that a skipped media step also means no SD mount and no `ES8311` / `Speaker ready` lines.

What to look for when judging a failure: the **absence** of `panic`, `abort()`, `Guru Meditation`, `Task watchdog` and
`rst:0x...` reset markers; and timestamps that increase continuously (a break means a reboot).

### B. Needs the screen / hands on

| # | Action | Expected |
| --- | --- | --- |
| 1 | Look at the menu page | seven tiles (all modules on): Setting, Gallery, Video, Audio, Camera, Plans, and Modules always last; landscape lays them out 4+3 on two rows, portrait 2×4, and nothing is clipped |
| 2 | Tap each of the seven tiles in turn and go back | every page opens and closes, and going back leaves no residue from the previous page |
| 3 | Open the Audio page | progress bar, elapsed/total time, the bitmap title line, the status line, the volume slider and the key hints all in place |
| 4 | Press K0 | sound comes out; the progress bar advances. Press K0 again to pause |
| 5 | Press K2 repeatedly (next track) | the track title follows, without tearing or hanging |
| 6 | Open Gallery and page through the images with K1/K2 | large images display; while paging, the second one is already prefetched (log `from the prefetch`) |
| 7 | Change the accent colour on the Settings page | takes effect immediately |
| 8 | Let the board settle on each of the four sides once | the picture and the touch rotate together, with no jitter back and forth near the boundaries |
| 9 | Open Modules, toggle a switch, then tap **Restart now** | the switch saves the new mask (log `Module 0x.. ..; saved mask 0x..`), `Restart requested from Modules` appears, the board restarts by itself, and the disabled tiles are gone from the menu after the restart |
| 10 | Insert a FAT card, power-cycle the board, and open Gallery / Video / Audio | the card mounts during boot before the screen's first transfer, the catalog is logged, and each media page sees the card's files |
| 11 | Boot with no card, then insert one | boot continues after `SD mount failed` and the media task retries until the card mounts; the card is never formatted |
| 12 | Disable all four media modules and restart | the log shows `Media skipped: Gallery, Video, Audio and Camera are disabled`, the menu comes up with the media tiles hidden, and no SD mount is attempted (a separate all-off-mask firmware serial log reported `Free PSRAM heap: 8,371,328` bytes versus `8,141,304` with all modules on: +230,024 B ≈ 225 KiB for the whole set, not per module; the SD-order fix itself has not been flashed) |

Items 9–12 cover the Modules page and the SD mount-order change. The all-off build in item 12 was flashed once for its serial log, but the Modules touch/restart flow, the SD cold-boot and missing-card paths, and the SD mount-order change have not been exercised on hardware; the SD-order fix has not been flashed at all.

Item 3 can only be judged **by looking at the screen**: the serial port will not say whether the title line and the volume row were laid out. The 3 px progress bar is thin, so it is the main thing to watch.

## Measured records

### 2026-10-07 first full on-hardware acceptance

| Item | Value |
| --- | --- |
| Build | `8124776-dirty` (`main`, build time Oct 7 2026 18:25:26), 1258 steps, **zero warnings** |
| Application size | `0x13b3d0` (1,291,216 bytes), app partition 4 MB, 69% free |
| Image SHA256 | `B1EEE1C0F09189932F81B49DF62302470319E838AA0EFB1D2B3DB9A34B9CA222` |
| Chip | ESP32-S3 (QFN56) rev v0.2, 8 MB embedded PSRAM, 40 MHz crystal, MAC `30:ed:a0:aa:c3:78` |
| Flashing | all three segments `Hash of data verified.` |
| Continuous run | ≥ 142 s with no reboot, no panic, no watchdog |

**The assets of that build really were in the image** (byte counts computed from symbol addresses read with `xtensa-esp32s3-elf-nm`, not estimated): `_binary_disc_132_rgb565a8_*` and `_binary_disc_132_cyan_rgb565a8_*` at 52272 bytes each (132×132×3), and `_binary_transport_{prev,play,pause,next}_rgb565a8_*` at 1728 bytes each (24×24×3). Those symbols no longer exist — the vinyl bitmaps were deleted from the repository on 2026-10-11 (see `docs/adr/0001-v4-ui-supersedes-cd-player.md`), so nothing in the current image exports `_binary_disc_*` or `_binary_transport_*`, and there is no address table to keep here. The background artwork and menu icons embedded today (seven menu icons at this writing) were not measured this way; `ui_start()` asserts their sizes at boot.

**All five pages exercised** (log timestamps within a single session):

| Observation | Log |
| --- | --- |
| **All four pages opened and returned from** | `Open page 1` (Home) → `Open page 2` (Gallery) → `Open page 3` (Audio) → `Open page 4` (Settings), with a `Return to menu` between each pair; the menu page itself is the boot default, `Menu ready: four icon buttons` |
| Opening the Audio page | `Open page 3` |
| MP3 decoding starts | `box3_dec: mp3 ... size=6335010 audio_start=61316 bitrate=320kbps` |
| Bitmap track title (that build's landscape 154×32 box, original Japanese title) | `title "MILLENNIUM PARADE,... - Blue.mp3": 24px tall in 154x32 box` |
| 12 next-track taps in a row, MP3 and FLAC included | 12 `box3_dec` + `title` pairs, none hung |
| Gallery large image | `Picture .../105.png: PNG 1672x941 -> 182x102, 1992341 bytes, 7906 ms` |
| Prefetch working | `prefetch 2/2 ready in 8067 ms` / `view 2/2 from the prefetch` |
| Settings accent colour | `Accent changed to cyan` / `Accent changed to pink` |
| Four-way rotation | `Orientation changed to portrait (240x320)` / `landscape` / `landscape-inverted` |

The `title` row is in that build's format: the renderer has since become the single 16 px scrolling line, which logs `title "<name>": <n> px wide` (see the serial table in section A above).

Known noise, not affecting function:

- `sdspi_transaction: cmd=52 / cmd=5, R1 response: command not supported`: when a card is mounted, the SD protocol
  probe finds that the card does not support CMD52/CMD5; this is normal negotiation.
- `Picture decode failed: ... (PNG: No error, ...)` immediately followed by `prefetch ... abandoned`: this is an
  unfinished prefetch being **deliberately abandoned when leaving the Gallery page**, yet it is logged as a decode failure. The wording misleads;
  it is not a defect. If it were changed, "the page has moved away" and "decoding really did fail" should be logged separately.

## Record template

Copy this into the record for the current verification run:

```text
Date:
Build: <git describe / short SHA>-<dirty?>, build time <Mon DD HH:MM:SS>
Size: <0x......> (<bytes> bytes), app partition <n>% free
Port: COM<nn>, chip rev <v0.x>, MAC <..:..:..:..:..:..>
Verification: whether all four write_flash segments were Hash verified
Modules: <saved mask, e.g. 0x3f; list any skipped boot steps>
Category A (serial): <tick each: PSRAM / AW9523 / SC7A20H / Menu ready / ES8311 / Speaker ready / SD / title; note any skipped steps>
Category B (hands-on): <tick each 1-12; 9–12 only when the Modules page and SD mount order changed>
Anomalies: <symptom + reproduction steps + the log lines at the time; write none if there are none>
Conclusion: <pass / conditional pass (list the conditions) / fail>
```
