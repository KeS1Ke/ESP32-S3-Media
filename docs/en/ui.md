# UI

[中文](../界面.md) · **English**

[Back to overview](../../README.md)

`components/ui` owns the main menu plus Setting, Gallery, Video, Audio, Camera, Wi-Fi, Plans, Usage and Modules. `PAGE_SETTINGS` is rewritten to Setting; there is no separate Settings screen. The text on screen is short English, and ordinary interface labels use only Montserrat 14 and 32. Song titles do not take that text path: every title (Latin, Chinese or Japanese) is drawn by the media task as the same fixed 16 px bitmap line — see [Media](media.md) and the Audio section below.

Widgets are created and deleted only in the LVGL task. Taps, back and accent-colour changes all record a request first, and the task clears the screen and rebuilds the current page. Rotation goes through the same rebuild path.

## Navigation and appearance

The seven icons of the main menu are ordered Setting, Gallery, Video, Audio, Camera, Plans, Modules; `Modules` is always last and always present, and the other tiles appear only for enabled blocks. They are not font symbols but embedded image assets: `assets/icons/icon-*.rgb565a8`, 66×66 RGB565A8 iOS-style app tiles, see [Build & assets](build-and-assets.md). The main menu has no back button. Sub-pages other than the fullscreen Gallery and Video have a 36×36 `<` in the top-left corner, an accent rule, and a Wi-Fi signal glyph at the top right. Gallery has no header and K0 returns to the menu; the Video page has no header either, and returns through its own 36×36 `<` chip because K0 is its play/pause key.

Sub-pages use a paper palette: background `#F2EDE4` to `#E8E2D6`, cards `#FFFCF7`, body `#1C1915`, muted text `#8A8478` (`UI_TEXT_MUTED`), dim text `#4A453C` (`UI_TEXT_DIM`, darker than muted). The accent defaults to Warm terracotta `#C45C26` and can switch to Cool teal `#1F7A8C`. Touch targets are roughly no smaller than 40×40. Landscape lays content out side by side, portrait stacks it. The two inverted poses reuse the corresponding landscape or portrait coordinates. Colour values follow the tokens in `components/ui/src/ui_priv.h`.

### Entrance animation

Every page rebuild plays an entrance animation on its widgets: `ui_entrance(obj, delay)` fades style opacity from 0 to 255 over 160 ms, with each widget starting after `delay` milliseconds. It changes opacity only, without moving widgets or affecting layout. The page header animates its back button, title and rules. Gallery has no entrance animation. Audio uses 40/60/80 ms for time, status and volume. On Setting, auto-rotate, accent and the device line start at 100/130/160 ms. Each visible menu button starts at 40 ms and is staggered by 45 ms (`40 + i*45`). Media refresh remains 200 ms by default and 40 ms on Audio; the Video page runs its own 5 ms timer on top.

These values survive a rebuild and return to their defaults after a reset:

| State | Default | Where it lives |
| --- | --- | --- |
| Current page | Main menu | UI |
| Gallery mode, file index, text page | Pics, the first one | media task |
| Picture Fit / Zoom | Fit | UI |
| Volume | 25% | UI and ES8311, RAM for this power-up only |
| Auto rotate | On | UI, stored in NVS `box3_set` |
| Accent colour | Warm | UI, stored in NVS `box3_set` |
| Module mask | All enabled `0x3F` | UI, stored in NVS `box3_set` (`mods`) |

Auto rotate, accent and the module mask are loaded from NVS in `ui_start()` and written back when they change; ordinary switch changes go through the non-blocking settings worker, while `Restart now` uses the blocking `settings_store_save_now()`. Volume is not stored; a reset returns it to 25%.

## Main menu

The background is the user-provided wallpaper. Landscape uses 66×66 buttons on a 74 px pitch: up to four visible tiles sit in one centred row at bottom offset -87; more than four use two rows (4+3 with all seven), the top row at -82 and the bottom row at -12, each centred. Portrait uses a translucent dock centred at the bottom: width 196, height `rows*74+4`, bottom offset -8; its 74×74 buttons form two columns of up to four rows, with an odd trailing tile centred. Disabled modules leave no gap and the visible tiles re-flow by the same rules. Tap an icon to open its page. Navigation is touch-only: short and long presses of K0/K1/K2 do nothing, and there is no key-focus outline. Key edges are drained while the menu is visible so a pending key action cannot carry into a page opened by touch.

## Setting

Enable `Phone control`, then tap `Scan QR` to show the pairing URL. Connect the phone to the same Wi-Fi and open the scanned link to pair automatically. `Address mode` retains manual address and six-digit code entry. The QR uses `http://device-address:8080/#pair=six-digits`; the page removes the fragment before posting the code for verification. It follows address/code changes and is hidden after pairing or while the service is off, starting, in error, or without an address. It is released with the Setting page.

The paired phone dashboard provides live view: open Camera on the device and enable preview on the phone. Hidden pages stop requesting frames; uploads pause preview. The shutter still saves photos on the SD card. Uploads support MP3/WAV/FLAC, JPG/JPEG/PNG/BMP and MJPEG AVI, from 1 byte to 128 MiB per file, with basenames up to 96 UTF-8 bytes. MP4/MOV/HEIC are not directly supported. Files go to MUSIC/PICTURE/VIDEO; existing names are rejected. Progress and confirmed save results are displayed. Each catalog holds at most 40 entries; updates may wait for video playback to end. Restart to rescan if the catalog queue was unavailable.

The menu uses the matching gear icon. The Display orientation card has been removed. One scrollable page. The status block refreshes about once a second: Sensor (Online / Offline), Uptime, and Storage (the SD summary and the remaining KB of 8-bit heap). Below that are the auto-rotate switch, the accent button (Warm / Cool), and `Wi-Fi >`. The device line reads `BOX3 / ST7789 / CHSC5432`. K0 returns to the menu.

When the sensor is offline the auto-rotate switch keeps its previous ON state and is greyed out, with `Sensor offline` beside it. Turning auto-rotate off stops the 100 ms pose sample, but the LVGL task still calls `board_accel_poll()` once a second as a health probe. Accent toggles between Warm and Cool, the rebuilt borders and sliders pick up the new colour, and the choice is written to NVS.

Voice control and Phone control are runtime switches on this page. With no media module enabled the voice switch is disabled and reads `Needs a media module`, because the microphone shares the media audio hardware.

Leaving this page deletes the 1-second timer, so that it cannot write to labels that have already been cleared.

## Modules

The last menu tile and the page header are both `Modules`; tap the header `<` or press K0 to return to the menu. The page lists six switches (`Modules` itself is not in the list and cannot be disabled):

| Switch | One-line note |
| --- | --- |
| Setting | `Wi-Fi, voice, phone` |
| Gallery | `SD pictures` |
| Video | `AVI playback` |
| Audio | `Music and speaker` |
| Camera | `Preview and capture` |
| Plans | `OpenCode Go usage` |

The switch states are the saved module mask: Setting `1<<0`, Gallery `1<<1`, Video `1<<2`, Audio `1<<3`, Camera `1<<4`, Plans `1<<5`, all enabled by default (`0x3F`), stored in NVS `box3_set` under `mods` (u32). Ordinary changes are written back by the non-blocking settings worker. The fixed hint reads `Changes apply after restart.`; the primary `Restart now` button calls `settings_store_save_now()` to persist the current mask synchronously, then calls `esp_restart()`.

A disabled module is skipped only on the next boot: when Setting and Plans are both off `wifi_init()` is skipped, when Gallery/Video/Audio/Camera are all off `media_start()` is skipped, and when Plans is off `plan_monitor_start()` is skipped. The menu hides the tile when it is next rebuilt and re-flows the remaining tiles. Turning only one media page off hides its entry; the four pages still share one media task. Voice control needs at least one media module because the microphone shares the media audio hardware, while voice and phone control still initialize at boot and stay idle.

## Gallery

The Gallery is a fullscreen stage: no header, no tool strip, and the only overlay is the small status/counter line at the bottom centre. The picture box is the whole screen (`gallery_box_w()` / `gallery_box_h()` return `ui_screen_w/h`, so 320×240 in landscape and 240×320 in portrait). Entering the page claims `MEDIA_VIEW_PICTURE` explicitly (`media_view_set_mode()`), because the Video page leaves the shared view in video mode. The picture area uses the campus illustration for the current pose and is swapped once the decoded SD content is ready. Navigation is on the physical keys, because the page has no touch controls: a short K0 returns to the menu, K1/K2 step backwards and forwards within the current mode, and a long press (~400 ms) runs the mode's second action. A long press of K0 (~400 ms) while a picture is showing asks to delete it: the status line reads `Delete? K2 yes` for 5 seconds, K2 unlinks that file from the card, and K0 or K1 cancels. There is still **no UI entry for a Pics / Video / Text switch** — `media_view_cycle()` has been removed — but video no longer needs one: it has its own page (see below), while text remains unreachable from the UI (see `docs/adr/0001-v4-ui-supersedes-cd-player.md`).

| Mode | Long press K1/K2 | K1 / K2 |
| --- | --- | --- |
| Pics | Fit and Zoom. Zoom magnifies the already-fitted picture by a further 1.5×, centres it and crops whatever falls outside the picture box; there is no panning, and pressing it again returns to Fit; Fit fits the picture entirely inside the picture box | previous picture, next picture |
| Text | Pg+, one page forward | previous text, next text |

The long-press action on K1/K2 follows the mode the media task is in (`keys_gallery_zoom()` in `ui_shell.c`): in Pics it toggles Fit / Zoom and in Text it pages one screenful forward; video playback moved to its own page on 2026-10-18, so there is no Video row any more. Since the Gallery is always in Pics, the reachable behaviour is the zoom toggle. K0 is armed rather than fired on the way down, so a release before 400 ms still returns to the menu. Holding K0 for 400 ms with a picture on screen arms delete; K2 then calls `media_view_delete()`, which unlinks the file that was current at confirm time (`/sdcard`, `/sdcard/PICTURE`, or `/sdcard/DCIM`) and removes that catalog entry. The next picture slides into place, or the previous one when the last picture was deleted. With none left, the campus placeholder comes back. A delete that was accepted still runs if the page is left immediately. Failure leaves the file in place and the status line reads `Delete failed`. While the prompt is up, K1/K2 do not step or zoom.

Because the picture fills the screen there is no 12 px side margin and no 136 px subtracted from the height: the image is scaled to fit the screen (landscape 320×240, portrait 240×320) and centred, and Zoom crops it against the screen edge instead of against an inset box. The status line is drawn over the bottom of the image rather than in a strip beside it, so there is no title bar and no Info line left for the picture to be kept clear of; the placeholder campus illustration is fitted the same way and cropped by the screen.

The status line is the only overlay: it shows `N / M` (index and count) when the mode has files, `Decoding N%` while Pics mode is decoding (for the meaning of progress 0–99 see [Media](media.md)), `Delete? K2 yes` while a delete is waiting to be confirmed, and otherwise the media task's `detail` string — with no card, no files, or a decode that fails, that spells out the reason and the picture stays on whatever is already displayed. After the last picture is deleted, the campus placeholder is shown again. There is no Info control and no credit toggle any more; the placeholder illustration's CC BY 3.0 attribution lives in [Build & assets](build-and-assets.md) and `assets/LICENSING.md`. Every 200 ms the UI reads the pixels and status published by the media task and only swaps the picture when the frame number changes, recomputing the scale when a new frame is bound.

Measured order of magnitude for one page rebuild (clear the screen, create the widgets, redraw the whole screen): about 90–115 ms for Gallery and about 63 ms for Setting (about 135–140 ms and 79–90 ms respectively before the optimisation); LVGL software rendering dominates (about 70–90 ms), of which flushing eight 32-line blocks takes about 7 ms. For this reason LVGL is compiled with `-O2` on its own (see `components/ui/CMakeLists.txt`), and the status line, clock and button captions are only written back to the widgets when the text has actually changed — every `lv_label_set_text()` re-lays out and redraws, yet in a 200 ms refresh almost all of the text is unchanged. For the cost of picture decoding itself see [Media](media.md).

> **Dates of the on-hardware data**: this set of rebuild timings and the Audio section's judgement that something is "invisible on hardware" both come from 2026-09-27…09-29, while a dev board was attached (the builds at the time did not record a commit), and nothing has been re-measured item by item since; for the 2026-10-07 on-hardware acceptance record see [Flashing & acceptance](flashing-and-acceptance.md).

## Video

Video remains fullscreen and aspect-fitted, with a 36×36 touch Back button at the top-left. The filename appears at the top; a translucent bottom panel shows file index, playback/pause/error state, volume percentage and key hints. Title and controls hide after 2.5 seconds of inactivity during playback, and remain visible while paused, stopped, in error or holding K0 for selection. Text updates every 200 ms while the frame handshake retains its 5 ms polling interval.

| Action | Behaviour |
| --- | --- |
| Short K0 (release before 400 ms) | Play/pause; replay the current file from the start when stopped |
| K1 / K2 alone | Volume -/+ 5%, clamped to 0–100%; no hold repeat |
| Hold K0 for at least 400 ms, then press K1 / K2 | Previous/next video, starting immediately; keep K0 held for further selections |
| Release after a long press or chord | No additional play/pause action |

A side key pressed before K0 reaches the hold threshold neither changes volume nor selects a file, and suppresses the short-release action. Simultaneous side presses are ignored. Volume is shared with Audio and is not independently persisted. Both playing and paused loops service volume changes on the media task; codec/I2C time during pause is included in the playback clock correction.

Entering starts the current AVI. Only the touch Back button returns; leaving stops video and does not resume music. Long filenames are ellipsized, and missing-card, empty-catalog, decoder-error and end states remain visible. No progress bar, seeking, looping or independent volume was added. Physical keys and layout still require device acceptance after flashing.
## Audio

The page shows progress, elapsed/total time, track title, status, volume and key hints in that order. The title is a single 16 px bitmap line drawn by the media task (one glyph pipeline for Latin, Chinese and Japanese); a name that does not fit scrolls horizontally at 24 px/s and holds for 0.9 s at each end. The status line keeps a 4 px gap below the title line.

| Key | One action on press |
| --- | --- |
| K0 | Play / pause |
| K1 | Previous track |
| K2 | Next track |

Each press fires after 30 ms of debounce. Holding and releasing do not fire further actions. Tap the header to return to the menu. Leaving this page pauses playback and releases title rendering resources while preserving the position. Explicit phone/voice play opens Audio automatically. Schematic pages 5/10 confirm that K0 and K1 are active-low, while K2 is active-high.

Volume has its own row below the status: `Vol N%` on the left and a horizontal slider on the right. Its range is 0–100%. The 8 px track has a 16 px extension above and below, giving a 40 px touch target. The knob and hit area stay clear of the status, volume text and bottom hints. Landscape uses one hint line and portrait uses two; the volume row is positioned from the hint's measured font height with a 4 px gap.

Dragging updates the percentage immediately and calls `media_audio_set_volume()` to publish the requested volume. The media task applies it to the ES8311, so the UI callback does not wait for I²C. Rotation and page changes keep the volume and initialize the rebuilt slider from it; reset restores 25%, with no NVS writes.

The upper progress bar is read-only because the media layer has no seek command. Volume uses touch; track changes and play/pause use the physical keys. Time, status, progress and title refresh from media snapshots at the page rate (40 ms on Audio, 200 ms elsewhere).

## Camera

Opened from the menu. The header returns to the menu, and so does a long press of K0. A short press of K0 takes a still, saved as `/sdcard/DCIM/IMG_NNNN.JPG`. A short press of K1 reviews the latest shot, or shows `No shot yet — press K0` when there is none. A short press of K2 toggles fit and fill. Mir / Flip / R90 in the top-right change only the preview, not the file on the card. The preview source is always 320×240; the display buffer becomes 240×320 only while R90 is on. While the camera is not streaming, the overlay reads `Opening camera...`, `Camera error`, or `Camera not ready — check GC0308 (J8)`.

## Wi-Fi

Opened from `Wi-Fi >` on Setting. The switch turns the radio on/off; Scan rescans the 2.4 GHz list (sorted by signal, strongest record per SSID, up to 24 entries; one automatic scan on entering the page when the radio is up), and Forget deletes the saved network. K1/K2 move through the list and K0 confirms: tapping a secured network opens the password editor with the touch keyboard (masked by default, eye toggles visibility), open networks confirm without a password; a long K0 keeps the existing back rule. Work runs in the background queue and the screen only reads status snapshots; a failed connection shows `Connection failed. Select network and retry password.`, a failed save shows `Connected, but saving failed. Reconnect to retry.`. While a provisioning hotspot session is running (no current UI entry starts one; the panel's Close is the way it ends), the page is covered by a QR panel: Join QR / Web QR toggle, hotspot name, password and countdown. During connecting/scanning or a hotspot session, the status-bar glyph blinks its three bars in the accent colour; there is no separate hotspot icon. Keys are configured on the phone only; this hotspot page is a notice page. Details are in [Provisioning](provisioning.md).

## Plans and Usage

Plans, opened from the menu, has a single OpenCode Go row. The right side shows the Rolling percent when a snapshot exists, otherwise Offline, Auth failed or Forbidden. That row opens Usage: Rolling, Weekly and Monthly bars plus a Refresh button (5-second click interval). There is no on-device Set key / Clear any more — subscription keys and clearing live in the paired phone dashboard, and the Usage footer points to `Phone control > Subscriptions`. With a stored key and Wi-Fi up, a successful fetch repeats every 15 minutes. Landscape keeps title/percent/bar per row; portrait retains the resetsAt timestamps. K0 goes from Usage back to Plans, and from Plans back to the menu. The header back button follows the same stack. Details are in [Usage](usage.md).

## Code

- `components/ui/src/ui_shell.c`
- `components/ui/src/ui_menu.c`
- `components/ui/src/ui_home.c`
- `components/ui/src/ui_modules.c`
- `components/ui/src/ui_gallery.c`
- `components/ui/src/ui_audio.c`
- `components/ui/src/ui_camera.c`
- `components/ui/src/ui_wifi.c`
- `components/ui/src/ui_plans.c`
- `components/ui/src/ui_usage.c`
- `components/ui/src/ui_state.c`: `PAGE_SETTINGS` → `ui_create_home()`
- `components/ui/src/ui_widgets.c`

Back navigates one level: Wi-Fi password editor → network list → Setting → menu; usage → Plans → menu. Subscription keys are configured only through the paired phone dashboard.

Pending settings and the active boot mask are separate: pages, menu entries and runtime controls use the boot snapshot until restart. A failed save keeps the selection and does not reboot; the error is scrolled into view for retry. If Audio was disabled at boot, media rejects audio commands before enqueueing (HTTP 409), leaving no pending page request. Video still uses the shared audio hardware.
