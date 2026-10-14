# UI

[中文](../界面.md) · **English**

[Back to overview](../../README.md)

`components/ui` owns five screens: the main menu, Home, Gallery, Audio and Settings. The text on screen is short English, and ordinary interface labels use only Montserrat 14 and 32. Song titles do not take that text path: every title (Latin, Chinese or Japanese) is drawn by the media task as the same fixed 16 px bitmap line — see [Media](media.md) and the Audio section below.

Widgets are created and deleted only in the LVGL task. Taps, back and accent-colour changes all record a request first, and the task clears the screen and rebuilds the current page. Rotation goes through the same rebuild path.

## Navigation and appearance

The four icons of the main menu are ordered Home, Gallery, Audio, Settings. They are not font symbols but embedded image assets: `assets/icons/icon-*.rgb565a8`, 66×66 RGB565A8 iOS-style app tiles, see [Build & assets](build-and-assets.md). The main menu has no back button. Sub-pages have a 36×36 `<` in the top-left corner that returns to the main menu; the fullscreen Gallery is the exception — it has no header, and K0 returns to the menu.

Sub-page backgrounds run from `#0a0e1f` to `#101a38` as a gradient, cards are `#1a2140`, body text `#f5f7ff`, muted text `#6b7494` (`UI_TEXT_MUTED` — used by card titles, the Home card titles, the Audio status line, the `Vol` prefix and the device line), dim text `#a6b0d6` (`UI_TEXT_DIM` — used by the Gallery status line (including `Decoding N%`), `/ 总时长`, the volume percentage, and `Sensor offline` and the Accent note in Settings; do not confuse it with muted text, it is brighter). The accent colour defaults to pink `#ffa8cb` (dark end `#d96a9e`) and can be switched to cyan `#5ee8f2` (dark end `#2f8fdd`). Touch targets are roughly no smaller than 40×40. Landscape lays content out side by side, portrait stacks it. The two inverted poses reuse the corresponding landscape or portrait coordinates. (The colour values follow the tokens in `components/ui/src/ui_priv.h`; `UI_TEXT_DIM`/`UI_TEXT_MUTED` are at `ui_priv.h:23-24`.)

### Entrance animation

Every page rebuild plays an entrance animation on its widgets: `ui_entrance(obj, delay)` fades style opacity from 0 to 255 over 160 ms, with each widget starting after `delay` milliseconds. It changes opacity only, without moving widgets or affecting layout. The page header animates its back button, title and rules. Home starts its hero at 40 ms and staggers each remaining row by 30 ms; Gallery has no entrance animation; Audio uses 40/60/80 ms for time, status and volume; Settings uses 40/50 and 70/80 ms for its two rows and 120 ms for the device label. The four menu buttons start at 40 ms and are staggered by 55 ms. Media refresh remains 200 ms by default and 40 ms on Audio.

These values survive a rebuild and return to their defaults after a reset:

| State | Default | Where it lives |
| --- | --- | --- |
| Current page | Main menu | UI |
| Gallery mode, file index, text page | Pics, the first one | media task |
| Picture Fit / Zoom | Fit | UI |
| Volume | 25% | UI and ES8311 |
| Auto rotate | On | UI |
| Accent colour | Pink | UI |

Auto rotate, accent colour and volume live only in this power-up's memory.

## Main menu

The background is the user-provided wallpaper. Landscape places four transparent 66×66 touch buttons along the bottom; portrait uses a 196×160 translucent dock with 74×74 buttons in a 2×2 grid. Tap an icon to open its page. Navigation is touch-only: short and long presses of K0/K1/K2 do nothing, and there is no key-focus outline. Key edges are drained while the menu is visible so a pending key action cannot carry into a page opened by touch.

## Home

Four status cards, refreshed roughly once a second. Two columns in landscape, four rows in portrait.

| Card | Content |
| --- | --- |
| Display | Landscape, Portrait, Landscape 180, Portrait 180 |
| SC7A20H | Online or Offline |
| Uptime | minutes and seconds converted from `esp_timer_get_time()` |
| SD / Mem | file counts for the four classes, and the remaining KB of 8-bit-accessible heap |

Leaving this page deletes the 1-second timer, so that it cannot write to labels that have already been cleared.

## Gallery

The Gallery is a fullscreen stage: no header, no tool strip, and the only overlay is the small status/counter line at the bottom centre. The picture box is the whole screen (`gallery_box_w()` / `gallery_box_h()` return `ui_screen_w/h`, so 320×240 in landscape and 240×320 in portrait). The picture area uses the campus illustration for the current pose and is swapped once the decoded SD content is ready. Navigation is on the physical keys, because the page has no touch controls: K0 returns to the menu, K1/K2 step backwards and forwards within the current mode, and a long press (~400 ms) runs the mode's second action. There is **no UI entry for the Pics / Video / Text switch**: `media_view_cycle()` has been removed and `media_view_step()` only moves within the current mode, so the mode stays at its boot default (Pics) and Video and Text are unreachable from the UI (see `docs/adr/0001-v4-ui-supersedes-cd-player.md`).

| Mode | Long press K1/K2 | K1 / K2 |
| --- | --- | --- |
| Pics | Fit and Zoom. Zoom magnifies the already-fitted picture by a further 1.5×, centres it and crops whatever falls outside the picture box; there is no panning, and pressing it again returns to Fit; Fit fits the picture entirely inside the picture box | previous picture, next picture |
| Video | Play and Pause | previous video, next video |
| Text | Pg+, one page forward | previous text, next text |

The long-press action follows the mode the media task is in (`keys_gallery_zoom()` in `ui_shell.c`): in Pics it toggles Fit / Zoom, in Text it pages one screenful forward, and in Video it starts or pauses playback. Since the mode is fixed at Pics, the reachable behaviour is the zoom toggle.

Because the picture fills the screen there is no 12 px side margin and no 136 px subtracted from the height: the image is scaled to fit the screen (landscape 320×240, portrait 240×320) and centred, and Zoom crops it against the screen edge instead of against an inset box. The status line is drawn over the bottom of the image rather than in a strip beside it, so there is no title bar and no Info line left for the picture to be kept clear of; the placeholder campus illustration is fitted the same way and cropped by the screen.

The status line is the only overlay: it shows `N / M` (index and count) when the mode has files, `Decoding N%` while Pics mode is decoding (`ui_audio.c:231-241`; for the meaning of progress 0–99 see [Media](media.md)), and otherwise the media task's `detail` string — with no card, no files, or a decode that fails, that spells out the reason and the picture stays on whatever is already displayed. There is no Info control and no credit toggle any more; the placeholder illustration's CC BY 3.0 attribution lives in [Build & assets](build-and-assets.md) and `assets/LICENSING.md`. Every 200 ms the UI reads the pixels and status published by the media task and only swaps the picture when the frame number changes, recomputing the scale when a new frame is bound.

Measured order of magnitude for one page rebuild (clear the screen, create the widgets, redraw the whole screen): about 90–115 ms for Gallery and about 63 ms for Home (about 135–140 ms and 79–90 ms respectively before the optimisation); LVGL software rendering dominates (about 70–90 ms), of which flushing eight 32-line blocks takes about 7 ms. For this reason LVGL is compiled with `-O2` on its own (see `components/ui/CMakeLists.txt`), and the status line, clock and button captions are only written back to the widgets when the text has actually changed — every `lv_label_set_text()` re-lays out and redraws, yet in a 200 ms refresh almost all of the text is unchanged. For the cost of picture decoding itself see [Media](media.md).

> **Dates of the on-hardware data**: this set of rebuild timings and the Audio section's judgement that something is "invisible on hardware" both come from 2026-09-27…09-29, while a dev board was attached (the builds at the time did not record a commit), and nothing has been re-measured item by item since; for the 2026-10-07 on-hardware acceptance record see [Flashing & acceptance](flashing-and-acceptance.md).

## Audio

The page shows progress, elapsed/total time, track title, status, volume and key hints in that order. The title is a single 16 px bitmap line drawn by the media task (one glyph pipeline for Latin, Chinese and Japanese); a name that does not fit scrolls horizontally at 24 px/s and holds for 0.9 s at each end. The status line keeps a 4 px gap below the title line.

| Key | One action on press |
| --- | --- |
| K0 | Play / pause |
| K1 | Previous track |
| K2 | Next track |

Each press fires after 30 ms of debounce. Holding and releasing do not fire further actions. Tap the header to return to the menu. Schematic pages 5/10 confirm that K0 and K1 are active-low, while K2 is active-high.

Volume has its own row below the status: `Vol N%` on the left and a horizontal slider on the right. Its range is 0–100%. The 8 px track has a 16 px extension above and below, giving a 40 px touch target. The knob and hit area stay clear of the status, volume text and bottom hints. Landscape uses one hint line and portrait uses two; the volume row is positioned from the hint's measured font height with a 4 px gap.

Dragging updates the percentage immediately and calls `media_audio_set_volume()` to publish the requested volume. The media task applies it to the ES8311, so the UI callback does not wait for I²C. Rotation and page changes keep the volume and initialize the rebuilt slider from it; reset restores 25%, with no NVS writes.

The upper progress bar is read-only because the media layer has no seek command. Volume uses touch; track changes and play/pause use the physical keys. Time, status, progress and title refresh from media snapshots every 200 ms.

## Settings

Two cards side by side in landscape, stacked in portrait.

- Auto rotate: the switch genuinely turns orientation detection on and off. When the sensor is not online the switch **keeps its previous ON state and is greyed out and disabled**, the card reads `Sensor offline`, and tapping it has no effect. If the sensor comes back online while the user is still on this page, the page is rebuilt and the switch becomes tappable again. With auto rotate off the 100 ms pose sampling stops, but the LVGL task still calls `board_accel_poll()` once at 1 Hz as a health probe (it only looks at the online state and does not trigger rotation), so if the sensor drops out while auto rotate is off, this page is likewise rebuilt and disables the switch once the dropout is detected.
- Accent: the button toggles between Pink and Cyan; after the rebuild the borders and sliders use the new colour immediately.
- Bottom device line: `BOX3 | ST7789 | CHSC5432`.

## Code

- `components/ui/src/ui_shell.c`
- `components/ui/src/ui_menu.c`
- `components/ui/src/ui_home.c`
- `components/ui/src/ui_gallery.c`
- `components/ui/src/ui_audio.c`
- `components/ui/src/ui_settings.c`
- `components/ui/src/ui_widgets.c`
