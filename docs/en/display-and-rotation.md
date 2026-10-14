# Display & rotation

[中文](../显示与旋转.md) · **English**

[Back to overview](../../README.md)

The panel's physical orientation is portrait 240×320. At boot the firmware turns it into the primary landscape 320×240, with the icons lined up along the bottom edge. All four poses share one orientation value, and the panel's `swap_xy` / `mirror` and the touch formulas are all derived from that one value.

The main menu uses the embedded `menu-bg-320x240.rgb565` in landscape and `menu-bg-240x320.rgb565` in portrait; the Gallery placeholder still uses `school-*.rgb565`. The two inverted poses follow the matching landscape or portrait layout.

## Refresh

The SPI clock is 40 MHz, mode 0, queue depth 6. The colour order is given to the driver as **RGB** (`.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB` in `board_lcd.c`), and colour inversion is enabled. Every RGB565 source in the project is true RGB565 with "red in the high 5 bits" — the embedded `assets/menu-bg-*.rgb565` / `assets/school-*.rgb565`, and the pixels `picture.c` packs out of PNG/JPEG/BMP — so telling the panel BGR swaps red and blue: a background painted with a blue sky renders orange, and the accent colour does not match the screen either. The byte swap in `board_lcd_flush()` is a different matter: it only fixes the word order on the SPI lines, and getting it wrong is a fully garbled picture, not two swapped channels. LVGL uses RGB565 partial refresh, with two DMA buffers of 320×32 lines each, allocated by `spi_bus_dma_memory_alloc()`.

**The frame rate has two different numbers, do not mix them up**: the panel scans its frame memory at the IC default of **60 Hz** (FRCTRL2(C6h) = `0Fh`; IDF's `esp_lcd_panel_st7789` init does not send this command, and the firmware writes it nowhere else; the `0Fh` row of the table on datasheet p.285 is 60 Hz), while **the redraw rate the firmware requests is `CONFIG_LV_DEF_REFR_PERIOD=33` ms (≈30 fps)**, and `ui_shell.c` further clamps `wait_ms` to `[10,100]` ms, so on hardware the screen content updates at roughly 30 fps.

On bandwidth, one full-screen 320×240 frame at 40 MHz and 16 bit/pixel is 153,600 B ≈ **30.7 ms (≈32 fps, calculated, excluding command overhead)**: a full-screen redraw cannot keep up with the panel's 60 Hz either way, only partial refresh can — one 320×32-line block is about 20 KB ≈ 4.1 ms. (ST7789.pdf p.44, p.285; the 40 MHz in `board_lcd.c`)

Before sending to the display the RGB565 byte order is swapped, then `esp_lcd_panel_draw_bitmap()` is called. Each block sent increments an incomplete counter, and the transfer-done callback decrements it and notifies LVGL. Before a rotation `board_lcd_wait_idle()` waits at most about 50 ms (the timeout is decided at the 10 ms tick granularity, worst case about 60 ms). On timeout this turn is postponed, and at most one warning is logged per second.

On the LVGL side, `lv_display_set_flush_wait_cb` is registered, with `board_lcd_flush_wait()` as the callback: while the incomplete counter is non-zero it does `vTaskDelay(1)` until it reaches zero. LVGL 9.2's `wait_for_flushing()` calls this callback only **once**, and on return unconditionally clears `disp->flushing`, so the waiting has to be done by the callback itself, and it must not sleep only once — as soon as it returns, LVGL will go and swap a buffer the DMA may still be reading. With no callback registered, which is the default, LVGL busy-waits with `while(disp->flushing)`, and a full-screen redraw of 8 blocks within about 35 ms starves the priority 4 media task (the MP3 look-ahead buffer is the first to go wrong); the I²S-feeding `audio_out` is priority 6, above lvgl's 5 (`audio_out.c:79`/`:448`, `ui_shell.c:288`), and is not among the starved. The price is that a transfer that really is stuck no longer recovers via the watchdog: the task is yielding the CPU, idle keeps feeding the watchdog, and the screen freezes with one warning logged per second. What freezes is not only the picture but the whole LVGL task — touch, rotation and page rebuilds all stop; this is a deliberate trade-off so as not to hand a buffer the DMA is still reading back to LVGL.

> **Dates of the on-hardware data**: every conclusion on this page marked "on hardware"/"on the board" was collected between 2026-09-27 and 09-30, while a board was attached (the builds of that time did not record a commit), and has not been re-tested point by point since; the workspace also has one on-hardware flash and power-on acceptance run on 2026-10-07, see [Flashing & acceptance](flashing-and-acceptance.md).

## The four poses

The on-hardware baseline for the primary landscape is `swap_xy = true`, `mirror = (true, false)`. The other three are turned from that same baseline. The portrait panel and touch have already been swapped to match the board.

| Pose | Resolution | swap_xy | mirror (x, y) | Touch: raw point `(raw_x, raw_y)` |
| --- | --- | --- | --- | --- |
| Primary landscape | 320×240 | yes | yes, no | `x = raw_y`, `y = 239 - raw_x` |
| Portrait | 240×320 | no | no, no | `x = raw_x`, `y = raw_y` |
| Inverted landscape | 320×240 | yes | no, yes | `x = 319 - raw_y`, `y = raw_x` |
| Inverted portrait | 240×320 | no | yes, yes | `x = 239 - raw_x`, `y = 319 - raw_y` |

The raw coordinate range the touch chip gives is 240×320. The read command is `20 00 00 2C`, followed by 7 bytes received. It counts as pressed when the first byte is `0xFF`, the second byte is non-zero, and the event nibble is 0 or 8. On one failed read, if the previous frame was still pressed, the coordinates are reused at most 3 times, to avoid a flicker to released just before the finger lifts.

## When it rotates

The orientation logic is in the LVGL task, on the same thread as widget creation and deletion.

1. Auto-rotation is on, and the SC7A20H is online.
2. At least 100 ms since the last sample. `board_accel_poll()` gives a clear candidate.
3. The same candidate has held for about 400 ms in a row, and differs from the current pose.
4. No touch is down at that moment. While a finger is held it keeps waiting, so that one tap does not cross into the new coordinate system.
5. The LCD's incomplete transfers have finished. Then the panel, the LVGL resolution and the touch mapping are changed, and the current page is rebuilt.

With auto-rotation off it stays in the current pose. Turning it back on resumes the stability test above. When the sensor is not online it stays in the current pose, and the auto-rotate switch on Home is shown disabled.

Sampling is valid at rest or while moving slowly. After the accelerometer value is shifted right by 4 bits it maps to `screen_x = sensor_y`, `screen_y = -sensor_x`. The low-pass coefficient is 0.25. When the resultant force falls outside roughly 0.65 g to 1.45 g, or X/Y are both too small, or the two axes are too close to tell the main axis apart, this sample yields no candidate and the picture keeps its current orientation. The main axis needs to be about 1.25 times the other axis: `+screen_y` is primary landscape, `-screen_y` is inverted landscape, `+screen_x` is portrait, `-screen_x` is inverted portrait.

While auto-rotation is on, `board_accel_poll()` prints one line of raw values and mapped screen coordinates every 100 polls (a 100 ms poll period, so about one line every 10 seconds; the first line at boot is printed immediately), to make it easy to check the mounting orientation against the board.

## Code

- `components/board/src/board_lcd.c`
- `components/board/src/board_touch.c`
- `components/board/src/board_accel.c`
- `orientation_apply()` and `lvgl_task()` in `components/ui/src/ui_shell.c`
