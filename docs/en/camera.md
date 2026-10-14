# Camera

[中文](../摄像头.md) · **English**

[Back to overview](../../README.md) · [UI](ui.md) · [Board](board.md)

> **Status (2026-10-12):** branch `feat/camera` has the HAL (`components/camera`, DVP + GC0308), the preview page `ui_camera.c`, capture-to-SD `capture.c` and the host simulator backend; **not yet accepted on real hardware** — pending checks are listed at the end. Design source: `/workspace/ESP32-BOX3-camera-gc0308-rework.md` beside the tree.

## Hardware

The board is the ALIENTEK **ATK_DNESP32S3B3**, which has an **on-board** J8 camera socket fitted with a TYS-SM30W-V1 module (GC0308, DVP parallel). The driver is `espressif/esp32-camera` (`^2.1.8`), producing QVGA 320×240 RGB565. Pins, power and SCCB are in [Board · On-board camera GC0308 (J8)](board.md#on-board-camera-gc0308-j8); the datasheet digest is in [Components · GC0308](components.md#gc0308-camera-sensor-enabled). Licences: [`assets/LICENSING.md`](../../assets/LICENSING.md).

## Page and navigation

| Item | Contract |
| --- | --- |
| Page id | `PAGE_CAMERA = 5`. Ids 0..4 remain menu / Home / Gallery / Audio / Settings (Settings is rewritten to Home when shown). Wi-Fi is 6, Plans is 7, Usage is 8 |
| Main menu | Five entries: Home, Gallery, Audio, Camera, Plans; landscape 3+2, portrait 2×3; icon `assets/icons/icon-camera.rgb565a8` |
| Back | Tap the header (same as Audio), or long-press K0 |
| Enter / leave | `camera_open()` on entering, `camera_close()` on leaving |

## Preview

- An LVGL timer (~33 ms) calls `camera_grab()` and draws the RGB565 frame full-screen.
- The preview source is always **320×240**. Portrait scales that frame with fit/fill. The display buffer becomes **240×320** only while R90 is on.
- A short K2 press toggles `fit` (letterbox) and `fill` (cover-crop).

### Orientation toggles

Three touch toggles in the top-right corner, shown green when on:

| Toggle | Effect |
| --- | --- |
| `Mir` | Horizontal mirror |
| `Flip` | Vertical flip |
| `R90` | Rotate 90° clockwise (for portrait) |

These toggles act **only on the UI display layer**. The K1 review thumbnail and the photos saved to the card keep the sensor's raw orientation. The module's real mounting orientation in J8 has not been confirmed on hardware; the toggles are there to correct it in the field.

## Status overlay

| Overlay | Meaning |
| --- | --- |
| Not ready | Opening: `Opening camera...`. Error: `Camera error`. No device: `Camera not ready — check GC0308 (J8)` |
| Shot counter and orientation marks | Number of saved shots; active toggles shown as `M` / `F` / `R90` |
| White flash | ~150 ms full-screen white flash on a successful capture |

## Keys

Long-press threshold matches the shell (~400 ms).

| Key | Action |
| --- | --- |
| K0 short | Capture |
| K0 long | Back to the main menu |
| K1 short | Toggle last-shot thumbnail review (`No shot yet — press K0` if none) |
| K2 short | Cycle preview fit / fill |
| K1 / K2 long | Reserved |

The main menu itself stays touch-only; K0/K1/K2 do not navigate there.

## Capture and save

- `camera_capture_still()` returns a **320×240 RGB565** copy (`is_jpeg = false`).
- The media task encodes it to JPEG with esp32-camera's `fmt2jpg` at **quality 80** and saves `/sdcard/DCIM/IMG_NNNN.JPG`; `NNNN` is the highest existing number + 1. Saving is asynchronous on the media task and never blocks the LVGL thread.
- The simulator follows the same flow with `stb_image_write.h` (RGB565 → RGB888 → JPEG, quality 80).
- Gallery's Pics mode treats `DCIM` as a second picture root alongside `PICTURE`.

## HAL notes

- The public header `components/camera/include/camera.h` is frozen: 320×240 little-endian RGB565 preview, double-buffered, `camera_grab` / `camera_release` must pair. A GC0308 capture returns an RGB565 copy (`is_jpeg=false`), which the upper layer encodes to JPEG. When picking the next `IMG_NNNN` number, old `.bmp` files in DCIM are counted too so new photos never collide with earlier BMP numbers (intentional).
- DVP backend `camera_dvp.c`: `camera_info()` reports `backend = "dvp"`. esp32-camera delivers big-endian RGB565; the HAL byte-swaps every pixel before handing it to the UI.
- Kconfig: DVP (GC0308) by default; `NONE` always reports no device.
- Host backends are chosen with `BX3_CAM` (`host-pattern` / `host-file` / `host-v4l2`), see the [simulator README](../../simulator/README.md).

## Pending checks on real hardware

- GPIO45 / GPIO46 are strapping pins: does the board cold-boot cleanly with the module driving them?
- Image orientation (decides whether the toggle defaults need changing).
- Preview tearing with Wi-Fi on (the esp32-camera README warns that RGB written straight to PSRAM can drop data).
- SCCB takes `board_i2c_lock()` through a linker wrapper. What still needs a hardware check is whether that lock is enough when touch reads, volume writes and the audio bus-reset recovery run at the same time.

## Code

- `components/camera/` (`camera_dvp.c`, `camera_stub.c`)
- `components/ui/src/ui_camera.c`
- `components/ui/src/ui_menu.c`
- `components/ui/src/ui_shell.c`
- `components/media/src/capture.c`
- `simulator/host/host_camera.c`


## Task and frame ownership

The UI copies preview pixels into its own buffer and immediately releases the HAL frame. Camera open/close and capture/save are commands consumed by the media task. Capture completion is a snapshot (`media_camera_info`); successful saves append the new picture to the catalog. SCCB transactions use the board I2C lock through linker wrappers. Settings live on Home. The menu is Home/Gallery/Audio/Camera/Plans. Camera stays page id 5; Wi-Fi, Plans and Usage are 6, 7 and 8.
