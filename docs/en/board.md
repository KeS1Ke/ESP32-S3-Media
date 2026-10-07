# Board layer

[中文](../板级.md) · **English**

[Back to overview](../../README.md)

`components/board` brings up I²C, the expander and the screen. The accelerometer is configured here; the touch coordinates and the rotation decision are in [Display & rotation](display-and-rotation.md). The speaker's ES8311 is added to the same I²C by the media task, see [Media](media.md).

## Power-up order

`board_init()` calls `board_io_init()` first, then `board_lcd_init()`.

1. Bring up I2C0, 400 kHz, internal pull-ups.
2. Attach the AW9523 and the CHSC5432. When the SC7A20H fails to attach, the accelerometer handle is left empty and the menu still boots.
3. Configure the AW9523 with read-modify-writes, keeping the previous state of the other pins on the expander. After every failed read-modify-write, do one bus reset and retry, up to 4 attempts; only when that still fails does it log the error and stop the boot (a first NAK caused by a cold-boot glitch does not restart the whole board). Wait 10 ms after the three steps.
4. Read the SC7A20H's `WHO_AM_I(0x0F)`. The value must be `0x11`. Once it passes, write `CTRL_REG1(0x20)=0x57` (100 Hz, three axes on) and `CTRL_REG4(0x23)=0x88` (high resolution, block update, ±2 g).
5. Initialise SPI2 and the ST7789.

When accelerometer reads fail temporarily, the UI calls `board_accel_recover()` about once a second. After about 20 consecutive failed samples, auto-rotation pauses and the current picture stays put.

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

Read and write according to the register semantics in the datasheet (`instruction/AW9523BTQR.pdf`): `0x13` is the P1 GPIO/LED mode (1 = GPIO), `0x05` is the P1 direction (0 = output), `0x03` is the P1 output level (read-modify-write, the remaining bits are kept). P1_7, P1_5, P1_4 and P1_0 are set to GPIO outputs; in the output level P1_7, P1_5 and P1_4 are high and P1_0 is low.

| Pin | Result |
| --- | --- |
| P1_7 | Releases the CHSC5432 reset |
| P1_5 | Turns on VDDA_3V3 (the analogue supply for the audio codec and the microphone ADC, RT9193-33 enable) |
| P1_4 | VBAT_EN |
| P1_0 | Pulled low, turns the backlight on |

Once configured it prints a three-line register snapshot (`AW9523 P0/P1/misc`). The expander registers are kept across MCU resets and are only cleared by a power loss or RSTN; the snapshot tells "factory default" apart from "state left behind by the previous session", and the `id` on the `misc` line should always be `23`.

The switch for the NS4150B amplifier is P0_5 on port 0, and is left to the audio initialisation so that this step does not rewrite the other bits of port 0.

## Code

- `components/board/include/board.h`
- `components/board/src/board.c`
- `components/board/src/board_io.c`
- `components/board/src/board_lcd.c`
- `components/board/src/board_accel.c`
