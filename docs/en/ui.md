# UI

[中文](../界面.md) · **English**

[Back to overview](../../README.md)

`components/ui` owns the main menu plus Setting, Gallery, Audio, Camera, Wi-Fi, Plans and Usage. `PAGE_SETTINGS` is rewritten to Setting; there is no separate Settings screen. The text on screen is short English, and ordinary interface labels use only Montserrat 14 and 32. Song titles do not take that text path: every title (Latin, Chinese or Japanese) is drawn by the media task as the same fixed 16 px bitmap line — see [Media](media.md) and the Audio section below.

Widgets are created and deleted only in the LVGL task. Taps, back and accent-colour changes all record a request first, and the task clears the screen and rebuilds the current page. Rotation goes through the same rebuild path.

## Navigation and appearance

The five icons of the main menu are ordered Setting, Gallery, Audio, Camera, Plans. They are not font symbols but embedded image assets: `assets/icons/icon-*.rgb565a8`, 66×66 RGB565A8 iOS-style app tiles, see [Build & assets](build-and-assets.md). The main menu has no back button. Sub-pages other than the fullscreen Gallery have a 36×36 `<` in the top-left corner, an accent rule, and a Wi-Fi signal glyph at the top right. Gallery has no header; K0 returns to the menu.

Sub-pages use a paper palette: background `#F2EDE4` to `#E8E2D6`, cards `#FFFCF7`, body `#1C1915`, muted text `#8A8478` (`UI_TEXT_MUTED`), dim text `#4A453C` (`UI_TEXT_DIM`, darker than muted). The accent defaults to Warm terracotta `#C45C26` and can switch to Cool teal `#1F7A8C`. Touch targets are roughly no smaller than 40×40. Landscape lays content out side by side, portrait stacks it. The two inverted poses reuse the corresponding landscape or portrait coordinates. Colour values follow the tokens in `components/ui/src/ui_priv.h`.

### Entrance animation

Every page rebuild plays an entrance animation on its widgets: `ui_entrance(obj, delay)` fades style opacity from 0 to 255 over 160 ms, with each widget starting after `delay` milliseconds. It changes opacity only, without moving widgets or affecting layout. The page header animates its back button, title and rules. Gallery has no entrance animation. Audio uses 40/60/80 ms for time, status and volume. On Setting, auto-rotate, accent and the device line start at 100/130/160 ms. The five menu buttons start at 40 ms and are staggered by 45 ms. Media refresh remains 200 ms by default and 40 ms on Audio.

These values survive a rebuild and return to their defaults after a reset:

| State | Default | Where it lives |
| --- | --- | --- |
| Current page | Main menu | UI |
| Gallery mode, file index, text page | Pics, the first one | media task |
| Picture Fit / Zoom | Fit | UI |
| Volume | 25% | UI and ES8311, RAM for this power-up only |
| Auto rotate | On | UI, stored in NVS `box3_set` |
| Accent colour | Warm | UI, stored in NVS `box3_set` |

Auto rotate and accent are loaded from NVS in `ui_start()` and written back when they change. Volume is not stored; a reset returns it to 25%.

## Main menu

The background is the user-provided wallpaper. Landscape places five transparent 66×66 touch buttons in a 3+2 grid; portrait uses a 196×248 translucent dock with 74×74 buttons in a 2×3 grid. Tap an icon to open its page. Navigation is touch-only: short and long presses of K0/K1/K2 do nothing, and there is no key-focus outline. Key edges are drained while the menu is visible so a pending key action cannot carry into a page opened by touch.

## Setting

The menu uses the matching gear icon. The Display orientation card has been removed. One scrollable page. The status block refreshes about once a second: Sensor (Online / Offline), Uptime, and Storage (the SD summary and the remaining KB of 8-bit heap). Below that are the auto-rotate switch, the accent button (Warm / Cool), and `Wi-Fi >`. The device line reads `BOX3 / ST7789 / CHSC5432`. K0 returns to the menu.

When the sensor is offline the auto-rotate switch keeps its previous ON state and is greyed out, with `Sensor offline` beside it. Turning auto-rotate off stops the 100 ms pose sample, but the LVGL task still calls `board_accel_poll()` once a second as a health probe. Accent toggles between Warm and Cool, the rebuilt borders and sliders pick up the new colour, and the choice is written to NVS.

Leaving this page deletes the 1-second timer, so that it cannot write to labels that have already been cleared.

## Gallery

The Gallery is a fullscreen stage: no header, no tool strip, and the only overlay is the small status/counter line at the bottom centre. The picture box is the whole screen (`gallery_box_w()` / `gallery_box_h()` return `ui_screen_w/h`, so 320×240 in landscape and 240×320 in portrait). The picture area uses the campus illustration for the current pose and is swapped once the decoded SD content is ready. Navigation is on the physical keys, because the page has no touch controls: a short K0 returns to the menu, K1/K2 step backwards and forwards within the current mode, and a long press (~400 ms) runs the mode's second action. A long press of K0 (~400 ms) while a picture is showing asks to delete it: the status line reads `Delete? K2 yes` for 5 seconds, K2 unlinks that file from the card, and K0 or K1 cancels. There is **no UI entry for the Pics / Video / Text switch**: `media_view_cycle()` has been removed and `media_view_step()` only moves within the current mode, so the mode stays at its boot default (Pics) and Video and Text are unreachable from the UI (see `docs/adr/0001-v4-ui-supersedes-cd-player.md`).

| Mode | Long press K1/K2 | K1 / K2 |
| --- | --- | --- |
| Pics | Fit and Zoom. Zoom magnifies the already-fitted picture by a further 1.5×, centres it and crops whatever falls outside the picture box; there is no panning, and pressing it again returns to Fit; Fit fits the picture entirely inside the picture box | previous picture, next picture |
| Video | Play and Pause | previous video, next video |
| Text | Pg+, one page forward | previous text, next text |

The long-press action on K1/K2 follows the mode the media task is in (`keys_gallery_zoom()` in `ui_shell.c`): in Pics it toggles Fit / Zoom, in Text it pages one screenful forward, and in Video it starts or pauses playback. Since the mode is fixed at Pics, the reachable behaviour is the zoom toggle. K0 is armed rather than fired on the way down, so a release before 400 ms still returns to the menu. Holding K0 for 400 ms with a picture on screen arms delete; K2 then calls `media_view_delete()`, which unlinks the file that was current at confirm time (`/sdcard`, `/sdcard/PICTURE`, or `/sdcard/DCIM`) and removes that catalog entry. The next picture slides into place, or the previous one when the last picture was deleted. With none left, the campus placeholder comes back. A delete that was accepted still runs if the page is left immediately. Failure leaves the file in place and the status line reads `Delete failed`. While the prompt is up, K1/K2 do not step or zoom.

Because the picture fills the screen there is no 12 px side margin and no 136 px subtracted from the height: the image is scaled to fit the screen (landscape 320×240, portrait 240×320) and centred, and Zoom crops it against the screen edge instead of against an inset box. The status line is drawn over the bottom of the image rather than in a strip beside it, so there is no title bar and no Info line left for the picture to be kept clear of; the placeholder campus illustration is fitted the same way and cropped by the screen.

The status line is the only overlay: it shows `N / M` (index and count) when the mode has files, `Decoding N%` while Pics mode is decoding (for the meaning of progress 0–99 see [Media](media.md)), `Delete? K2 yes` while a delete is waiting to be confirmed, and otherwise the media task's `detail` string — with no card, no files, or a decode that fails, that spells out the reason and the picture stays on whatever is already displayed. After the last picture is deleted, the campus placeholder is shown again. There is no Info control and no credit toggle any more; the placeholder illustration's CC BY 3.0 attribution lives in [Build & assets](build-and-assets.md) and `assets/LICENSING.md`. Every 200 ms the UI reads the pixels and status published by the media task and only swaps the picture when the frame number changes, recomputing the scale when a new frame is bound.

Measured order of magnitude for one page rebuild (clear the screen, create the widgets, redraw the whole screen): about 90–115 ms for Gallery and about 63 ms for Setting (about 135–140 ms and 79–90 ms respectively before the optimisation); LVGL software rendering dominates (about 70–90 ms), of which flushing eight 32-line blocks takes about 7 ms. For this reason LVGL is compiled with `-O2` on its own (see `components/ui/CMakeLists.txt`), and the status line, clock and button captions are only written back to the widgets when the text has actually changed — every `lv_label_set_text()` re-lays out and redraws, yet in a 200 ms refresh almost all of the text is unchanged. For the cost of picture decoding itself see [Media](media.md).

> **Dates of the on-hardware data**: this set of rebuild timings and the Audio section's judgement that something is "invisible on hardware" both come from 2026-09-27…09-29, while a dev board was attached (the builds at the time did not record a commit), and nothing has been re-measured item by item since; for the 2026-10-07 on-hardware acceptance record see [Flashing & acceptance](flashing-and-acceptance.md).

## Audio

The page shows progress, elapsed/total time, track title, status, volume and key hints in that order. The title is a single 16 px bitmap line drawn by the media task (one glyph pipeline for Latin, Chinese and Japanese); a name that does not fit scrolls horizontally at 24 px/s and holds for 0.9 s at each end. The status line keeps a 4 px gap below the title line.

| Key | One action on press |
| --- | --- |
| K0 | Play / pause |
| K1 | Previous track |
| K2 | Next track |

Each press fires after 30 ms of debounce. Holding and releasing do not fire further actions. Tap the header to return to the menu. Leaving this page while a track is playing pauses it and keeps the position; K0 on the way back resumes from there. Schematic pages 5/10 confirm that K0 and K1 are active-low, while K2 is active-high.

Volume has its own row below the status: `Vol N%` on the left and a horizontal slider on the right. Its range is 0–100%. The 8 px track has a 16 px extension above and below, giving a 40 px touch target. The knob and hit area stay clear of the status, volume text and bottom hints. Landscape uses one hint line and portrait uses two; the volume row is positioned from the hint's measured font height with a 4 px gap.

Dragging updates the percentage immediately and calls `media_audio_set_volume()` to publish the requested volume. The media task applies it to the ES8311, so the UI callback does not wait for I²C. Rotation and page changes keep the volume and initialize the rebuilt slider from it; reset restores 25%, with no NVS writes.

The upper progress bar is read-only because the media layer has no seek command. Volume uses touch; track changes and play/pause use the physical keys. Time, status, progress and title refresh from media snapshots at the page rate (40 ms on Audio, 200 ms elsewhere).

## Camera

Opened from the menu. The header returns to the menu, and so does a long press of K0. A short press of K0 takes a still, saved as `/sdcard/DCIM/IMG_NNNN.JPG`. A short press of K1 reviews the latest shot, or shows `No shot yet — press K0` when there is none. A short press of K2 toggles fit and fill. Mir / Flip / R90 in the top-right change only the preview, not the file on the card. The preview source is always 320×240; the display buffer becomes 240×320 only while R90 is on. While the camera is not streaming, the overlay reads `Opening camera...`, `Camera error`, or `Camera not ready — check GC0308 (J8)`.

## Wi-Fi

Opened from `Wi-Fi >` on Setting. There is no on-screen keyboard. The button reads `Set up Wi-Fi` when disconnected and `Set up new network` when connected, with Forget beside it. A short press of K0 starts or stops provisioning; a long press returns to the menu and leaves the hotspot up. While connected, K1/K2 move between Set up and Forget. The provisioning view shows a QR code (120×120 in landscape, 104×104 in portrait), the hotspot name, the password, and a status line (`Waiting for phone...`, `Phone connected`, `Connecting to "..."`, `Failed - retry on phone`). After STA connects the QR view closes, the hint reads `Wi-Fi saved. Submit the API key on the phone.`, and the hotspot stays up for at least two more minutes. During provisioning the status-bar glyph blinks its three bars in the accent colour; there is no separate hotspot icon. A failed saved network shows `Connection failed - tap Set up`. Details are in [Provisioning](provisioning.md).

## Plans and Usage

Plans, opened from the menu, has a single OpenCode Go row. The right side shows the Rolling percent when a snapshot exists, otherwise Offline, Auth failed or Forbidden. That row opens Usage: Rolling, Weekly, Monthly, plus Refresh, Set key and Clear. With a stored key and Wi-Fi up, a successful fetch repeats every 15 minutes. Set key opens the provisioning hotspot so the key can be submitted from the phone portal; a new key for the same plan replaces the old one and clears the previous usage immediately. K0 goes from Usage back to Plans, and from Plans back to the menu. The header back button follows the same stack. Details are in [Usage](usage.md).

## Code

- `components/ui/src/ui_shell.c`
- `components/ui/src/ui_menu.c`
- `components/ui/src/ui_home.c`
- `components/ui/src/ui_gallery.c`
- `components/ui/src/ui_audio.c`
- `components/ui/src/ui_camera.c`
- `components/ui/src/ui_wifi.c`
- `components/ui/src/ui_plans.c`
- `components/ui/src/ui_usage.c`
- `components/ui/src/ui_state.c`: `PAGE_SETTINGS` → `ui_create_home()`
- `components/ui/src/ui_widgets.c`
