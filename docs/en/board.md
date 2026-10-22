# Board layer

[中文](../板级.md) · **English**

[Back to overview](../../README.md)

`components/board` brings up I²C, the expander and the screen. The accelerometer is configured here; the touch coordinates and the rotation decision are in [Display & rotation](display-and-rotation.md). The speaker's ES8311 is added to the same I²C by the media task, see [Media](media.md).

## Power-up order

`board_init(bool storage_enabled)` runs `board_io_init()`, then `board_keys_init()`, then `board_lcd_init(storage_enabled)`. `storage_enabled` is true when at least one media module (Gallery, Video, Audio or Camera) is enabled in the saved module mask; it decides whether boot mounts the SD card.

1. Bring up I2C0, 400 kHz, internal pull-ups.
2. Attach the AW9523 and the CHSC5432. When the SC7A20H fails to attach, the accelerometer handle is left empty and the menu still boots.
3. Configure the AW9523 with read-modify-writes, keeping the previous state of the other pins on the expander. After every failed read-modify-write, do one bus reset and retry, up to 4 attempts; only when that still fails does it log the error and stop the boot (a first NAK caused by a cold-boot glitch does not restart the whole board). Wait 10 ms after the three steps.
4. Read the SC7A20H's `WHO_AM_I(0x0F)`. The value must be `0x11`. Once it passes, write `CTRL_REG1(0x20)=0x57` (100 Hz, three axes on) and `CTRL_REG4(0x23)=0x88` (block data update, ±2 g, DLPF[1:0]=01 — bit3 is a digital-filter bit, not a resolution bit; see the b2 note in [Components](components.md#b-codedocumentation-inconsistent-with-the-datasheet-or-needing-confirmation-from-the-schematic-sheet)).
5. Initialise the three physical keys: K0 on GPIO0 as an input (read only, never driven, so download/boot mode is not disturbed), and K1/K2 as AW9523 P0_0/P0_1 inputs — K1 is pressed low and K2 pressed high, the opposite polarity — with 30 ms debounce. If the AW9523 key pins cannot be configured the step only logs a warning and K1/K2 stay unavailable.
6. Initialise SPI2 and the ST7789. When media is enabled, mount the SD card between creating the LCD panel IO and the first LCD transfer — see the next section.

When accelerometer reads fail temporarily, the UI calls `board_accel_recover()` about once a second. After about 20 consecutive failed samples, auto-rotation pauses and the current picture stays put.

## SD before the first LCD transfer

`board_lcd_init(bool storage_enabled)` first creates the SPI bus and the LCD panel IO — at this point the LCD chip select is held high and no command has been sent — and only then initialises the ST7789 panel. When `storage_enabled` is true it calls `board_sd_mount()` between those two steps, so the card has entered SPI mode before the screen's first transfer on the shared SPI2 bus. ESP-IDF's `sdspi_share` documentation requires exactly that order: an SD card sharing an SPI bus with an LCD must enter SPI mode before the LCD's first command, or it can miss that command.

The early mount is best effort: a failure only logs `Early SD mount failed (%s); media will retry` and boot continues. `board_sd.c` is the sole owner of the mount — the boot call and the media task's retry both go through `board_sd_mount()`, which caches the successful `sdmmc_card_t` and returns `ESP_OK` immediately on later calls. It never formats the card and never scans its contents. With every media module disabled, `storage_enabled` is false and boot does not touch the card at all.

## Pins and addresses

| Signal | GPIO or address | Purpose |
| --- | --- | --- |
| I²C SCL / SDA | GPIO2 / GPIO3 | AW9523, CHSC5432, SC7A20H, ES8311 |
| AW9523 | `0x59` | Touch reset, backlight, codec power, amplifier |
| CHSC5432 | `0x2E` | Touch |
| SC7A20H | `0x19` | Gravity vector |
| ES8311 | `0x18` | Audio DAC, attached by the media task |
| LCD SCLK / MOSI / MISO | GPIO15 / GPIO16 / GPIO17 | SPI2, screen |
| LCD CS / DC | GPIO47 / GPIO48 | Chip select and data/command |
| SD CS | GPIO18 | Shares SPI2 with the screen |

The screen reset is wired to the board reset line, and the reset GPIO in the panel configuration is `-1`. The MISO and the SD chip select get their pull-ups enabled during initialisation. The pins follow `instruction/BOX3.pdf` in the local workspace, and that reference material is not committed with this repository; the datasheet digests for the individual components (package, power, I²C address, register semantics, gaps in the datasheets) are in [Components](components.md).

## What this AW9523 step does

Read and write according to the register semantics in the datasheet (`instruction/AW9523BTQR.pdf`): `0x13` is the P1 GPIO/LED mode (1 = GPIO), `0x05` is the P1 direction (0 = output), `0x03` is the P1 output level (read-modify-write, the remaining bits are kept). P1_7, P1_6, P1_5, P1_4 and P1_0 are set to GPIO outputs; in the output level P1_7, P1_6, P1_5 and P1_4 are high and P1_0 is low.

| Pin | Result |
| --- | --- |
| P1_7 | Releases the CHSC5432 reset |
| P1_6 | Turns on VDD_2V8 (GC0308 camera supply), kept on |
| P1_5 | Turns on VDDA_3V3 (the analogue supply for the audio codec and the microphone ADC, RT9193-33 enable) |
| P1_4 | VBAT_EN |
| P1_0 | Pulled low, turns the backlight on |

Once configured it prints a three-line register snapshot (`AW9523 P0/P1/misc`). The expander registers are kept across MCU resets and are only cleared by a power loss or RSTN; the snapshot tells "factory default" apart from "state left behind by the previous session", and the `id` on the `misc` line should always be `23`.

The switch for the NS4150B amplifier is P0_5 on port 0, and is left to the audio initialisation so that this step does not rewrite the other bits of port 0.


## On-board camera GC0308 (J8)

This board (ALIENTEK ATK_DNESP32S3B3) has an on-board J8 camera socket fitted with a TYS-SM30W-V1 module (GC0308, DVP parallel). The driver is `espressif/esp32-camera` (`^2.1.8`), with the backend in `components/camera/src/camera_dvp.c`; the page and save path are in [Camera](camera.md). Pins come from the local schematic extraction (`instruction/`, not committed).

| Signal | GPIO / source | Notes |
| --- | --- | --- |
| D0–D5 | GPIO7, 8, 9, 10, 11, 12 | |
| D6 / D7 | GPIO4 / GPIO5 | |
| PCLK | GPIO45 | strapping pin |
| VSYNC | GPIO6 | |
| HREF (net CAM_LREF) | GPIO46 | strapping pin |
| XCLK / MCLK | On-board Y2 24 MHz crystal through R46 | `pin_xclk = -1`; `xclk_freq_hz` still set to 24 MHz |
| PWDN | Not found on any GPIO / expander pin in the schematic | `pin_pwdn = -1` |
| RESET | AW9523 P1_7 (TP_CAM_RESET, shared with the CHSC5432 touch reset) | `pin_reset = -1`, software reset only |
| SCCB | Shares I²C0 (GPIO2 / GPIO3), address `0x21` | `pin_sccb_sda/scl = -1`, `sccb_i2c_port = 0` |
| 2.8 V supply | AW9523 P1_6 (VDD_2V8_EN, U4 RT9193-28) | Driven high by `board_io_init()` and kept on |

- Output is QVGA 320×240 RGB565. esp32-camera delivers big-endian; the HAL byte-swaps each pixel to little-endian.
- None of the 11 DVP GPIOs were used by the firmware before, so there is no conflict.
- SCCB transfers take `board_i2c_lock()` through linker wrappers (`camera_sccb.c:6-21`), so they are serialised with every other user of the board I²C bus.

Pending on real hardware: clean cold boot with GPIO45/46; image orientation; preview tearing with Wi-Fi on; the SCCB path's lock granularity and how long it holds `board_i2c_lock()` while touch reads, volume writes and the audio bus-reset recovery wait.

## Code

- `components/board/include/board.h`
- `components/board/src/board.c`
- `components/board/src/board_io.c`
- `components/board/src/board_keys.c`
- `components/board/src/board_lcd.c`
- `components/board/src/board_sd.c`
- `components/board/src/board_accel.c`
