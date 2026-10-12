# UI

[中文](../界面.md) · **English**

[Back to overview](../../README.md)

`components/ui` owns the main menu and the feature pages. Branch `feat/opencode-usage` adds a first-class main-menu tile **Plans** (plan list → OpenCode Go usage detail); the backend is documented in [Usage](usage.md). The text on screen is short English, and ordinary interface labels use only Montserrat 14 and 32. Song titles do not take that text path: every title (Latin, Chinese or Japanese) is drawn by the media task as the same fixed 16 px bitmap line — see [Media](media.md) and the Audio section below.

**Menu tile counts (product intent — do not confuse with this tip):**

| Tip | Main-menu tiles |
| --- | --- |
| This tip (on `origin/main`, before PR #7) | Still the old **4 tiles** Home / Gallery / Audio / Settings; Plans enums/pages land with Lucchini, then either “old 4 + Plans” or follow #7 first |
| [PR #7](https://github.com/KeS1Ke/ESP32-BOX3/pull/7) Home+Settings | **3 tiles** Home / Gallery / Audio (Settings folded into Home; `PAGE_SETTINGS` redirects) |
| PR #7 + this module | **4 tiles** Home / Gallery / Audio / **Plans** |
| PR #7 + Camera + this module | **5 tiles** Home / Gallery / Audio / Camera / **Plans** |

Plans is always the last tile. On this tip the product intent is **4 tiles** Home / Gallery / Audio / Plans (`PAGE_SETTINGS` kept off-menu). Widget pixels and dock sizes wait for Lucchini’s **commit hash** — uncommitted WIP is not copied into this handbook.

Widgets are created and deleted only in the LVGL task. Taps, back and accent-colour changes all record a request first, and the task clears the screen and rebuilds the current page. Rotation goes through the same rebuild path.

## Navigation and appearance

The main-menu icons are not font symbols but embedded image assets: `assets/icons/icon-*.rgb565a8`, 66×66 RGB565A8 iOS-style app tiles, see [Build & assets](build-and-assets.md). Plans needs a new icon (e.g. `icon-plans` from `assets/icons/make_icons.py`) — **pending artwork and menu wiring**. The main menu has no back button. Sub-pages have a 42×42 `<` in the top-left: usually back to the menu; **Usage is specified to return to Plans first** (shell TODO in `ui_shell.c`).

Sub-page backgrounds run from `#0a0e1f` to `#101a38` as a gradient, cards are `#1a2140`, body text `#f5f7ff`, muted text `#6b7494` (`UI_TEXT_MUTED` — used by card titles, the Home card titles, the Gallery Info credit, the Audio status line, the `Vol` prefix and the device line), dim text `#a6b0d6` (`UI_TEXT_DIM` — used by the Gallery status line (including `Decoding N%`), `/ 总时长`, the volume percentage, and `Sensor offline` and the Accent note in Settings; do not confuse it with muted text, it is brighter). The accent colour defaults to pink `#ffa8cb` (dark end `#d96a9e`) and can be switched to cyan `#5ee8f2` (dark end `#2f8fdd`). Touch targets are roughly no smaller than 40×40. Landscape lays content out side by side, portrait stacks it. The two inverted poses reuse the corresponding landscape or portrait coordinates. (The colour values follow the tokens in `components/ui/src/ui_priv.h`; `UI_TEXT_DIM`/`UI_TEXT_MUTED` are at `ui_priv.h:23-24`.)

### Page enum

`ui_page_t` is **append-only**. This tip currently has `PAGE_MENU, PAGE_HOME, PAGE_GALLERY, PAGE_AUDIO, PAGE_SETTINGS`. This module appends:

- `PAGE_PLANS` — plan list (tile target)
- `PAGE_USAGE` — usage detail (v1 = OpenCode Go)

If the tip already has `PAGE_WIFI` / `PAGE_CAMERA`, append after those. On PR #7, `PAGE_SETTINGS` is retained and redirects to Home; on this tip Settings remains its own page.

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

The background is the user-provided wallpaper. This tip still uses four landscape 66×66 bottom buttons and a portrait 196×160 2×2 dock (Home / Gallery / Audio / Settings). After Plans (and PR #7 / Camera) the tile count follows the matrix above; landscape centring reuses the existing offset scheme — **exact coordinates wait for Lucchini’s menu commit**. Tap an icon to open its page. Navigation is touch-only: short and long presses of K0/K1/K2 do nothing, and there is no key-focus outline. Key edges are drained while the menu is visible so a pending key action cannot carry into a page opened by touch.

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


## Plans (plan list)

Opened from the main-menu tile. Title **Plans**. v1 shows at least one row **OpenCode Go ›**; the trailing summary may show used % / `No key` / `Offline`. Tap the row to open `PAGE_USAGE`. Back → main menu.

Keys (shell contract, wiring pending): K0 short returns to the menu. Layout and hairline list styling should match Home / future Wi‑Fi rows; details land in Lucchini’s `ui_plans.c`. Behaviour and privacy: [Usage](usage.md).

## Usage (OpenCode Go detail)

Opened from Plans. Shows Rolling (5h) / Weekly / Monthly used percentages and `resetsAt`, plus an Online / Offline / No key / Auth failed status line. Actions: Refresh, Set API key, Clear key. The screen shows only a masked key, never the full secret.

Fetch requires Wi‑Fi STA connected and a key in NVS; offline paints cache only. SoftAP Captive key inject is **deferred on this branch** (needs Wi‑Fi). Back → Plans (not straight to the menu). See [Usage](usage.md).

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
- `components/ui/src/ui_plans.c` (pending Lucchini)
- `components/ui/src/ui_usage.c` (pending Lucchini)
- `components/ui/src/ui_widgets.c`
- `components/plan_monitor/` — HTTP / parse / NVS; see [Usage](usage.md)
