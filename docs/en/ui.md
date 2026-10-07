# UI

[中文](../界面.md) · **English**

[Back to overview](../../README.md)

`components/ui` owns five screens: the main menu, Home, Gallery, Audio and Settings. The text on screen is short English, and the only fonts are Montserrat 14 and 32. File-name titles choose between two drawing paths: track titles that are printable ASCII are drawn by the UI straight from the font, while names containing non-ASCII bytes such as Chinese are still drawn by the media task into a small RGB565 image (these two fonts only have Latin glyphs) — see [Media](media.md) and the Audio section below.

Widgets are created and deleted only in the LVGL task. Taps, back and accent-colour changes all record a request first, and the task clears the screen and rebuilds the current page. Rotation goes through the same rebuild path.

## Navigation and appearance

The four icons of the main menu are ordered Home, Gallery, Audio, Settings. They are not font symbols but embedded image assets: `assets/icons/icon-*.rgb565a8`, 66×66 RGB565A8 iOS-style app tiles, see [Build & assets](build-and-assets.md). The main menu has no back button. Sub-pages have a 42×42 `<` in the top-left corner that returns to the main menu.

Sub-page backgrounds run from `#0a0e1f` to `#101a38` as a gradient, cards are `#1a2140`, body text `#f5f7ff`, muted text `#6b7494` (`UI_TEXT_MUTED` — used by card titles, the Home card titles, the Gallery Info credit, the Audio status line, the `Vol` prefix and the device line), dim text `#a6b0d6` (`UI_TEXT_DIM` — used by the Gallery status line (including `Decoding N%`), `/ 总时长`, the volume percentage, and `Sensor offline` and the Accent note in Settings; do not confuse it with muted text, it is brighter). The accent colour defaults to pink `#ffa8cb` (dark end `#d96a9e`) and can be switched to cyan `#5ee8f2` (dark end `#2f8fdd`). Touch targets are roughly no smaller than 40×40. Landscape lays content out side by side, portrait stacks it. The two inverted poses reuse the corresponding landscape or portrait coordinates. (The colour values follow the tokens in `components/ui/src/ui_priv.h`; `UI_TEXT_DIM`/`UI_TEXT_MUTED` are at `ui_priv.h:23-24`.)

### Entrance animation

Every page rebuild plays an entrance animation on its widgets: `ui_entrance(obj, dist, delay)` (`ui_widgets.c:170-192`) fades the style opacity from 0 to 255 over 220 ms while dropping `translate_y` from `dist` back to 0, and `delay` is each widget's own start offset. It only changes the style opacity / translate and takes no part in layout, so the page's 200 ms refresh timer does not fight the animation for position. `ui_page_header()` already sets it up for the back button, the title and the colour bar (`ui_widgets.c:221-223`); each page then adds it to its own cards, buttons and sliders in visual order: Home's four cards are staggered by 50 ms (`ui_home.c:96`), Gallery's box / mode button / three bottom buttons / Info run from 60 ms to 180 ms (`ui_gallery.c:138-143`), Audio's disc and ring enter together, its three transport buttons at 100 / 120 / 140 ms and its slider at 150 ms (`ui_audio.c:125-126`, `:240-242`, `:183`/`:233`), and Settings' two cards at 60 / 120 ms (`ui_settings.c:80-81`). The main menu has no entrance animation (there is no `ui_entrance()` call in `ui_menu.c`).

These values survive a rebuild and return to their defaults after a reset:

| State | Default | Where it lives |
| --- | --- | --- |
| Current page | Main menu | UI |
| Gallery mode, file index, text page | Pics, the first one | media task |
| Picture Fit / Zoom, whether the credit is shown | Fit, credit hidden | UI |
| Volume | 25% | UI and ES8311 |
| Auto rotate | On | UI |
| Accent colour | Pink | UI |

Auto rotate, accent colour and volume live only in this power-up's memory.

## Main menu

The background is a full-screen campus illustration with a layer of roughly 20% dark blue over it. In landscape the four 66×66 buttons sit on the bottom edge; the buttons themselves are transparent, touch-only areas — the 66×66 tile seen on screen is the button's entire appearance (a 56×56 app tile plus a baked-in shadow, see [Build & assets](build-and-assets.md)). In portrait this becomes a 196×160 semi-transparent dock at the bottom, with 74×74 buttons in a 2×2 grid, so that a single vertical column does not block the whole background. Tapping an icon opens the corresponding page.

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

The top bar is back, the title and the mode button. The mode cycles through Pics, Video and Text. The picture area uses the campus illustration for the current pose and is swapped once the decoded SD content is ready. The bottom bar, left to right, is Prev, Next, the right-hand function button and Info.

| Mode | Right-hand function button | Prev / Next |
| --- | --- | --- |
| Pics | Fit and Zoom. Zoom magnifies the already-fitted picture by a further 1.5×, centres it and crops whatever falls outside the picture box; there is no panning, and pressing it again returns to Fit; Fit fits the picture entirely inside the picture box | previous picture, next picture |
| Video | Play and Pause | previous video, next video |
| Text | Pg+, one page forward | previous text, next text |

The picture box leaves 12 px on each side (24 px in total, `GALLERY_BOX_W = ui_screen_w - 24`) and subtracts a further 136 px from the full-screen height; the image is centred on the page and then moved up 18 px. That makes the landscape box 296×104 (centre y=102, top edge 50, bottom edge 154) and the portrait box 216×184 (centre y=142, top edge 50, bottom edge 234). The bottom edge of the page-header back / mode buttons is at y=48; the Info line occupies 68–84 from the bottom and the status line 50–66: with the box filled out in Text mode the image's top edge is 2 px from the page header and its bottom edge 2 px from the Info line, so neither landscape nor portrait overlaps the status line or the Info line (Zoom crops against the picture box, so it cannot overflow either). The placeholder campus illustration uses the same fit ratio multiplied by 1.5 again, and is cropped by the picture box.

Info shows or hides `Homunculus | CC BY 3.0`. With no card, no files, or a decode that fails, the status line spells out the reason and the picture stays on whatever is already displayed; while Pics mode is decoding the status line becomes `Decoding N%` (`ui_audio.c:391-397`; for the meaning of progress 0–99 see [Media](media.md)), so that a picture still being decoded does not look like a hang. Every 200 ms the UI reads the pixels, title and status published by the media task and only swaps the picture when the frame number changes; on a mode change (Pics' Zoom would otherwise persist) it recomputes the scaling once.

Measured order of magnitude for one page rebuild (clear the screen, create the widgets, redraw the whole screen): about 90–115 ms for Gallery and about 63 ms for Home (about 135–140 ms and 79–90 ms respectively before the optimisation); LVGL software rendering dominates (about 70–90 ms), of which flushing eight 32-line blocks takes about 7 ms. For this reason LVGL is compiled with `-O2` on its own (see `components/ui/CMakeLists.txt`), and the status line, clock and button captions are only written back to the widgets when the text has actually changed — every `lv_label_set_text()` re-lays out and redraws, yet in a 200 ms refresh almost all of the text is unchanged. For the cost of picture decoding itself see [Media](media.md).

> **Dates of the on-hardware data**: this set of rebuild timings and the Audio section's judgement that something is "invisible on hardware" both come from 2026-09-27…09-29, while a dev board was attached (the builds at the time did not record a commit), and nothing has been re-measured item by item since; for the 2026-10-07 on-hardware acceptance record see [Flashing & acceptance](flashing-and-acceptance.md).

## Audio

Laid out like a CD player: in **landscape** the disc is on the left and a column of information on the right; in **portrait** the disc is on top with the information stacked below it. The disc is an embedded 132×132 RGB565A8 bitmap (`assets/vinyl/disc-132.rgb565a8`); the grooves, the diagonal highlight, the centre label and the spindle hole are all baked into the image, which is generated programmatically by `assets/vinyl/make_vinyl.py` (no external assets are pulled in, so no credit is required). The label comes in a pink and a cyan version: switching the accent colour swaps in `disc-132-cyan.rgb565a8`, because the colour is baked into the bitmap and only by following the theme does it avoid clashing with the surrounding ring, buttons and slider.

All the coordinates of both layouts (all taken from `lv_obj_align()` calls in `ui_audio.c`; centred items are relative to the screen width):

| Element | Landscape 320×240 | Portrait 240×320 |
| --- | --- | --- |
| Disc bitmap (`UI_DISC_EDGE` = 132×132) | top-left `(10, 76)` | top-left `(54, 56)`, horizontally centred |
| Progress ring `lv_arc` (148×148, = 132 + 16) | top-left `(2, 68)`, concentric with the disc | top-left `(46, 48)`, concentric with the disc |
| Track title box `media_title_area()` | `320 - 166` = **154×32** | `240 - 24` = **216×16** |
| Track-title bitmap / text label | top-left `(158, 74)`, width 154 | centred at the top, `y = 200`, width 216 |
| Status line | top-left `(158, 94)`, width 154; hidden when the track title is a bitmap | not created (there is no room in portrait) |
| Clock | 32 px at `(158, 114)`; the 14 px `/ 总时长` at `(158, 152)` | one 32 px line, centred at the top, `y = 220` |
| Three transport buttons (`ui_icon_button()`, 46 / 44 px) | top-left x = 158 / 208 / 258, `y = 172` → centres (181,195), (231,195), (281,195) | centred at the top, x = −58 / 0 / +58, `y = 262` → centres (62,284), (120,284), (178,284) |
| Volume slider (10 / 8 px tall) | 212×10 (`320 - 108`), top-left `(12, 219)`, 0–100% maps to x = 12 → 224 | 148×8 (`240 - 92`), top-left `(36, 308)` |
| Volume percentage label | top-left `(258, 217)` | top-left `(194, 304)`, plus a `Vol` prefix at `(10, 304)` |

The coordinates correspond to `ui_audio.c:139-182` (portrait) and `:187-232` (landscape); for the entrance animation see "Entrance animation" above.

The 148×148 `lv_arc` around the disc is the play position: the 3 px track uses the static text colour at 40% opacity — with the panel colour the contrast against the near-black background is only a few levels, which is invisible on hardware; the indicator arc is the accent colour, running clockwise from 12 o'clock, with 0–100 derived from played / total duration. It is not clickable: the media task has no seek command, so the ring does not accept dragging. When the total duration is 0 (the decoder has not worked out the length yet) the ring stays where it is rather than returning to the start.

The transport buttons are three round buttons (`ui_icon_button()`, 46 px in landscape and 44 px in portrait) whose icons are 24×24 embedded bitmaps — Montserrat has no icon glyphs, so there is no `LV_SYMBOL_PLAY` to use. The play button swaps its source between the play and pause images according to state. When disabled, the button itself fades **and** the icon is dimmed by hand as well: LVGL does not pass `LV_STATE_DISABLED` down to child objects, so relying on the button style alone would leave the icon at full brightness.

Track titles have two drawing paths: when the media task publishes the track-title text alongside (printable ASCII), the UI draws it with its own Montserrat 14 label plus `LV_LABEL_LONG_DOT`, which adds an ellipsis instead of hard-truncating overlong text; when the name contains non-ASCII bytes (Chinese, Japanese) it switches to the bitmap drawn by the media task, because these two fonts only have Latin glyphs. The bitmap's available box comes from the layout rather than the full screen width: in landscape `media_title_area(ui_screen_w - 166, 32)` (154 px wide on the right, two 16 px lines), in portrait `(ui_screen_w - 24, 16)`. With a box height of 16 the renderer shrinks the glyphs to 8 px to fit two lines, which makes Chinese and Japanese smaller than the status line next to them, so landscape is given the full 32 px; the price is that **the status line is hidden while landscape shows a bitmap track title** — that column cannot hold both a 32 px track title and the status line. The track title is displayed statically and does not scroll (scrolling would keep retransmitting the image and looks torn).

The clock is two lines in landscape: 32 px elapsed time + a 14 px `/ 总时长`; in portrait it is merged into a single 32 px line, `已播 / 总时长`, because portrait still has to fit the transport buttons and the volume below the disc and there is no room for a second line. The status line (`Ready 1/5`, `No SD card` and so on) is shown only in landscape, and is hidden when the track title uses a bitmap; portrait has no room for it.

The volume is a thin slider (10 px in landscape, 8 px in portrait, with no shadow on the knob); landscape shows only the percentage, portrait adds a `Vol` prefix. The range is 0–100, and dragging writes the current value to the ES8311. The default volume at boot is 25%.

With no tracks the three transport buttons are disabled. The status comes from the media task, for example `No SD card`, `No music`, `Speaker offline`, `Ready 1/4`, `Playing 1/4`, `Paused 1/4`, `Cannot decode 3/11`. Once a track reaches the end of the file the next one in the list is opened automatically; the test is "did we read EOF" rather than "did we ever decode a frame" — when the decoder stalls mid-file it returns 0 frames without having reached the end of the file, and in that case playback stops on that track with `Cannot decode` spelled out instead of silently skipping to the next one.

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
