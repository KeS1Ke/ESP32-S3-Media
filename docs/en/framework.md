# Framework

[中文](../框架.md) · **English**

[Back to overview](../../README.md)

This page is for anyone adding something to the firmware: the layering, module ownership, interface contracts, the rules for creating and refreshing a page (feature block), and the checklist for adding a feature block. Feature details are in the individual handbooks; this page covers structure and constraints only.

## Boot chain and tasks

`main/main.c` runs nine steps in a fixed order. After `settings_store_init()` and `settings_store_load()` read the settings, the saved module mask decides whether three of them run:

- `wifi_init()`: runs when Setting or Plans is enabled; skipped when both are off. The Setting page's Wi-Fi entry and voice/phone rows, and the plan monitor, depend on it.
- `media_start()`: runs when any of Gallery, Video, Audio or Camera is enabled; when all four are off the whole media suite is skipped (media task, codec/I2S bring-up, SD mount). The four media pages share that one task; turning only one off hides its entry without splitting the task.
- `plan_monitor_start()`: runs when Plans is enabled; when skipped there is no 1 s scheduler timer, NVS read/cache or background HTTPS refresh. The refresh/set-key API returns `ESP_ERR_INVALID_STATE` for a monitor that never started, so `/api/plans` actions from the paired phone report an error instead of crashing.

`resource_guard_boot_report()`, `settings_store_init()`, `board_init(media_module)`, `voice_control_init()`, `remote_control_init()` and `ui_start()` always run. Voice and phone control start idle (a mutex only) and are enabled at runtime from Setting; module changes affect the boot chain after a restart, and the menu applies the boot mask after restart. A failure in `settings_store_init`, `wifi_init`, `plan_monitor_start`, `voice_control_init` or `remote_control_init` only logs a warning and does not stop the later steps.

Settings persistence stores `rot`, `acc` and `mods` (the `settings_t.modules` mask) in NVS `box3_set`; the boot gate reads `mods`.

Settings are read before board initialization. When any media module is enabled, `board_init(media_module)` mounts SD before the first LCD SPI transfer so the card enters SPI mode first; with all media modules disabled, mounting is skipped. `board_sd.c` owns the low-level mount, while the media task reuses a successful mount, scans files and retries failures. Failure never formats the card or prevents the screen from starting. This ordering fix has been compiled; cold-boot mounting and retries still require hardware validation.

```mermaid
flowchart LR
  app["app_main"] --> rg["resource_guard_boot_report()"]
  rg --> set["settings_store_init() / settings_store_load()"]
  set --> board["board_init(media_module) — SD before LCD traffic"]
  board --> wifi["wifi_init() — Setting or Plans"]
  wifi --> media["media_start() — any media block"]
  media --> plan["plan_monitor_start() — Plans"]
  plan --> voice["voice_control_init()"]
  voice --> remote["remote_control_init()"]
  remote --> ui["ui_start()"]
```

| Task / execution unit | Priority | Stack | Responsibility |
| --- | --- | --- | --- |
| main_task | — | — | Runs the conditional boot chain above, then returns |
| media | 4 | 32 KB | SD, directory, decode, PCM output; consumes one FIFO command per pass |
| lvgl | 5 | 10 KB | LVGL rendering, touch, rotation, page rebuilds |
| audio_out | 6 | 3072 B | Pulls from the 64 KB PCM ring to feed the I2S DMA; created by the media task during codec init (`audio_hw_init()`, `audio_out.c:444`; task created at `:466`) |
| voice | 4 | 8 KB | After the switch is on: loads the model, captures, resamples and runs MultiNet6 recognition; the UI only requests the switch (`voice_control.c`) |
| esp_timer | 22 | — | Periodic callbacks such as the LVGL tick (2 ms) |

The layering is one-way: ui uses board, media, camera, wifi, plan_monitor, settings_store, voice_control and remote_control only through their public headers. board does not know the layers above it; media does not know LVGL widgets; ui never touches I2C/SPI/SD files.

## Module ownership

| Path | Role | Public header |
| --- | --- | --- |
| `main/main.c` | The nine boot steps (Wi-Fi, media and plan monitor gated by the module mask) | — |
| `components/board` | Platform: I2C, AW9523, ST7789, touch, accelerometer | `include/board.h` |
| `components/media` | SD, image/video/text decode, audio, still capture | `include/media.h` |
| `components/camera` | GC0308 preview and capture HAL | `include/camera.h` |
| `components/wifi` | STA and SoftAP web provisioning | `include/wifi.h` |
| `components/plan_monitor` | OpenCode Go usage and API key | `include/plan_monitor.h` |
| `components/settings_store` | NVS for auto-rotate, accent and the module mask | `include/settings_store.h` |
| `components/voice_control` | Offline Mandarin voice control: model load, capture, recognition, command enqueue | `include/voice_control.h` |
| `components/remote_control` | Phone-control HTTP service (8080): pairing, media/voice/camera commands and subscription key configuration | `include/remote_control.h` |
| `components/resource_guard` | Admission, temporary reservation and reclaim for voice/HTTP startup | `include/resource_guard.h` |
| `components/ui` | Main menu, feature pages, shared widgets | `include/ui.h` (`ui_start()`, `ui_keys_tick()`) |
| `components/ui/src/ui_priv.h` | Component-internal contract: page enum, widget pointers, shared widgets | Component-internal |
| `assets/` | Two menu wallpapers, two campus illustrations, and seven menu icons (settings/gallery/video/audio/camera/plans/modules; replacements must be the same size) | — |
| `sdcard/` | On-card assets (UNIGBK/JP16 and so on) | — |

Inside the ui component:

| File | Ownership |
| --- | --- |
| `ui_shell.c` | Shell: lvgl task, rotation, rebuilds, `ui_show_page()`, cross-page refresh timer registration |
| `ui_menu.c` | Main menu |
| `ui_state.c` | Global state, and `ui_create_for_page()` which dispatches inner pages to each `ui_create_*()` |
| `ui_widgets.c` | All the shared widgets live here (prototypes in `ui_priv.h`): `ui_label()`, `ui_button()`, `ui_button_primary()` (solid primary button in the accent colour), `ui_card()` (card surface), `ui_set_text()` (writes back to the widget only when the text has changed), `ui_page_header()`, `ui_entrance()` (entrance animation), `ui_bind_rgb565()` / `ui_bind_rgb565a8()` (bitmap binding), `ui_switch_style()` (the Setting/Modules switch look) |
| `ui_home.c` | Home: status, auto-rotate, accent, Wi-Fi entry |
| `ui_modules.c` | Modules: six module switches and `Restart now` |
| `ui_gallery.c` | Gallery |
| `ui_audio.c` | Audio; also holds the cross-page refresh `ui_refresh_media()` |
| `ui_camera.c` | Camera |
| `ui_wifi.c` | Wi-Fi |
| `ui_plans.c` / `ui_usage.c` | Plans and usage |

## Page (feature block) contract

- The page enum `ui_page_t` (`ui_priv.h`): MENU / HOME / GALLERY / AUDIO / SETTINGS / CAMERA=5 / WIFI=6 / PLANS=7 / USAGE=8 / VIDEO=9 / MODULES=10. `ui_show_page()` rewrites `PAGE_SETTINGS` to HOME.
- **The only path that builds a page is `ui_show_page()`**: clear the screen → reset the widget pointers the previous page registered → the menu calls `ui_create_menu()`, every other page goes through `ui_create_for_page()` (implemented in `ui_state.c`). Anywhere that wants a rebuild only sets `ui_rebuild_requested = true`, and `apply_pending()` in the lvgl task consumes it centrally.
- The menu has seven entries: Setting, Gallery, Video, Audio, Camera, Plans and Modules. `Modules` is always present; the other tiles appear only for enabled blocks. Wi-Fi is opened from Setting; Usage is opened from Plans.
- Each feature block implements one `void ui_create_<block>(void)`:
  1. starts with `ui_page_header("<title>")` (except the main menu, which encapsulates the back key, and the fullscreen Gallery, which has no header and returns to the menu with K0);
  2. uses only the shared widgets from `ui_priv.h` and the public headers of board, media, camera, wifi, plan_monitor and settings_store;
  3. writes the widget pointers it needs for refresh back to the globals in `ui_state.c`, so they can be rebound after a rebuild;
  4. creates and deletes its own page-private timers (see `ui_home_timer`; `ui_show_page()` cleans them up centrally).
- Rule for event callbacks: **only set flags and send commands**. Time-consuming work goes to the lvgl task loop or the media task (even the volume slider only records the target value and sets a dirty flag; the I²C write happens in the media task).
- Refresh runs on two paths:
  - the single cross-page timer `ui_refresh_media()` (registered in `ui_shell.c`, defined in `ui_audio.c`): 200 ms by default, 40 ms on the Audio page (`UI_AUDIO_REFRESH_MS`); polls `media_audio_info()` / `media_view_info()`, and rebinds only when the frame number/title number changes;
  - page-private timers (Home: 1 second).
- Entrance animation: `ui_entrance(obj, delay)` fades style opacity from 0 to 255 over 160 ms; `delay` staggers the order. `ui_page_header()` sets it up for the back button, title and colour bar, and feature blocks apply it to their own cards, buttons and sliders. It only changes opacity, without changing layout or taking part in pointer resets after a rebuild.
- Rotation: the shell owns it (`orientation_apply()`), the conditions are in [Display & rotation](display-and-rotation.md); feature blocks are unaware of orientation and only lay out adaptively from `ui_screen_w/h`.
- Back to the main menu: `ui_page = PAGE_MENU; ui_rebuild_requested = true;`.

## Data and concurrency contract

- The `media` task writes only its own buffers (frame, track title image) and publishes them with an atomic buffer flip plus an incrementing id; the UI reads snapshots and rebinds only when the id changes. The UI reports the frame it is displaying with `media_view_bound()`; the media task does not overwrite the buffer that frame lives in: for video it drops the frame (skips it and carries on), for a still image/text it waits for the buffer to become available (interruptible by a command/stop, released by a 1 second timeout). Buffer details are in [Media](media.md).
- UI → media always goes through the command/query interface in `media.h`; the UI does not read the SD card, does not touch the decoders, does not touch I2C.
- Widgets are created, changed and deleted only in the lvgl task; no other task may call LVGL.
- I2C0 is a shared bus: sequences that span two transfers (touch "command + read", expander "read-modify-write", codec register access) are serialised with `board_i2c_lock()`, and a failed transfer is retried after `i2c_master_bus_reset()`. Codec power-up initialisation holds the lock across the whole sequence and does one power cold reset of the audio chip before writing registers (see [Media](media.md)).
- `board_lcd_flush_wait()` waits without bound and is only for LVGL's flush_wait callback; wherever a time limit is needed, use `board_lcd_wait_idle()` (see the comment in `board.h`).

## Build & assets

- Component sources are **listed file by file**: a new `.c` must be added to `SRCS` in the matching `CMakeLists.txt`; dependencies go in `REQUIRES`; embedded files go in `EMBED_FILES`.
- Asset sizes are asserted at runtime (`ui_shell.c` checks the two menu wallpapers, the two campus illustrations, and the settings/gallery/video/audio/camera/plans/modules icons at boot). `icon-home.rgb565a8` is neither embedded nor checked. Replacement assets must be the same size.
- Build: `.artifacts/scripts/build.ps1` (IDF 5.5.5, `idf.py --no-ccache build`); the on-hardware serial port is COM11, use `.artifacts/scripts/capture_serial.py` to capture logs.
- Documentation: level 1 is `README.md` + level 2 `docs/`; a new feature needs its handbook, and the block table on this page must be updated.

## Adding a feature block (steps)

1. `ui_priv.h`: add the `PAGE_<X>` enum, `void ui_create_<x>(void);`, and `extern` for the widget pointers you need.
2. Create `src/ui_<x>.c` and implement `ui_create_<x>()`.
3. `ui_state.c`: define the new widget pointers and the state that survives a rebuild (with default values).
4. Add a `case` in `ui_create_for_page()` in `ui_state.c`, and register the new pointers for reset in the cleanup section of `ui_show_page()` in `ui_shell.c`.
5. `components/ui/CMakeLists.txt`: add `src/ui_<x>.c` to `SRCS`.
6. Main menu: add the icon, page and module bit to `menu_entries` in `ui_menu.c`; the visible tiles are collected from the module mask and laid out by count.
7. When new data capability is needed: first define the interface in `board.h`/`media.h` and state which thread owns it, then implement it in the matching component; the UI never touches hardware or the file system directly.
8. Documentation: add the page description to `docs/界面.md`; update the block table on this page.
9. Verification: build + one pass on hardware (enter/back/rotation/rapid taps).

## Review block map (source soundness)

| # | Feature block | Scope |
| --- | --- | --- |
| 1 | Boot, main menu and page shell | `main/main.c`, `ui_shell.c`, `ui_menu.c`, `ui_widgets.c`, `ui_state.c` |
| 2 | Home | `ui_home.c` |
| 3 | Gallery (page and view state) | `ui_gallery.c` + `ui_audio.c::ui_refresh_media()` |
| 4 | Audio (page and audio chain) | `ui_audio.c`, `audio_dec.c`, `audio_out.c` |
| 5 | Settings (Home) | `ui_home.c`; `PAGE_SETTINGS` → `ui_create_home()` (`ui_state.c`) |
| 10 | Camera | `components/camera/`, `ui_camera.c`, `capture.c` |
| 11 | Wi-Fi provisioning | `components/wifi/`, `ui_wifi.c` |
| 12 | Usage | `components/plan_monitor/`, `ui_plans.c`, `ui_usage.c` |
| 13 | Settings persistence | `components/settings_store/` |
| 14 | Video (page and view mode) | `ui_video.c`; `media_view_set_mode()` and `media_view_info_t::name` in `media.h`/`media.c` (numbering continues the historical sequence) |
| 15 | Modules (module switches) | `ui_modules.c`; menu filtering and boot gating for the module mask (`ui_menu.c`, `main/main.c`) |
| 6 | Media task core | `media.c`, `media_internal.h` |
| 7 | Image and video pipelines | `picture.c`, `video.c` |
| 8 | Text and font ROM pipeline | `text_draw.c` |
| 9 | Board layer | `board.c`, `board_io.c`, `board_lcd.c`, `board_touch.c`, `board_accel.c` |
