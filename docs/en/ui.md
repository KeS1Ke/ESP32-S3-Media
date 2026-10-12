# UI

[中文](../界面.md) · **English**

[Back to overview](../../README.md)

`components/ui` owns the main menu and the feature pages. Branch `feat/opencode-usage` adds a first-class main-menu tile **Plans** (plan list → OpenCode Go usage detail); the backend is documented in [Usage](usage.md). The text on screen is short English, and ordinary interface labels use only Montserrat 14 and 32. Song titles do not take that text path: every title (Latin, Chinese or Japanese) is drawn by the media task as the same fixed 16 px bitmap line — see [Media](media.md) and the Audio section below.

**Menu tile counts (tip vs merge matrix):**

| Tip | Main-menu tiles |
| --- | --- |
| This tip `feat/opencode-usage` @ `7fc6978` (UI `31473a0` + shell/host `7fc6978`) | **4 tiles** Home / Gallery / Audio / **Plans** (`PAGE_SETTINGS` enum kept, Settings off the menu) |
| [PR #7](https://github.com/KeS1Ke/ESP32-BOX3/pull/7) Home+Settings (no Plans) | **3 tiles** Home / Gallery / Audio (Settings folded into Home) |
| PR #7 + this module | Still **4 tiles** … / **Plans** (same product intent as this tip) |
| PR #7 + Camera + this module | **5 tiles** Home / Gallery / Audio / Camera / **Plans** |

Plans is always the last tile. The menu opens `PAGE_PLANS` only — never put `PAGE_USAGE` on the menu. Geometry and widgets follow Lucchini `31473a0` (`ui_menu.c` / `ui_plans.c` / `ui_usage.c`); K0 and host `usage_store` follow Sanya `7fc6978`.

Widgets are created and deleted only in the LVGL task. Taps, back and accent-colour changes all record a request first, and the task clears the screen and rebuilds the current page. Rotation goes through the same rebuild path.

## Navigation and appearance

The main-menu icons are not font symbols but embedded image assets: `assets/icons/icon-*.rgb565a8`, 66×66 RGB565A8 iOS-style app tiles, see [Build & assets](build-and-assets.md). The fourth tile uses `icon-plans` (`make_icons.py` + `assets/icons/source/plans.png`). The main menu has no back button. Sub-pages have a 42×42 `<` in the top-left: usually back to the menu; **Usage returns to Plans first** (`ui_shell.c`: on Plans, K0 → menu; on Usage, K0 → Plans).

Sub-page backgrounds run from `#0a0e1f` to `#101a38` as a gradient, cards are `#1a2140`, body text `#f5f7ff`, muted text `#6b7494` (`UI_TEXT_MUTED` — used by card titles, the Home card titles, the Gallery Info credit, the Audio status line, the `Vol` prefix and the device line), dim text `#a6b0d6` (`UI_TEXT_DIM` — used by the Gallery status line (including `Decoding N%`), `/ 总时长`, the volume percentage, and `Sensor offline` and the Accent note in Settings; do not confuse it with muted text, it is brighter). The accent colour defaults to pink `#ffa8cb` (dark end `#d96a9e`) and can be switched to cyan `#5ee8f2` (dark end `#2f8fdd`). Touch targets are roughly no smaller than 40×40. Landscape lays content out side by side, portrait stacks it. The two inverted poses reuse the corresponding landscape or portrait coordinates. (The colour values follow the tokens in `components/ui/src/ui_priv.h`; `UI_TEXT_DIM`/`UI_TEXT_MUTED` are at `ui_priv.h:23-24`.)

### Page enum

`ui_page_t` is **append-only** (`ui_priv.h` @ `31473a0`):

`PAGE_MENU` · `PAGE_HOME` · `PAGE_GALLERY` · `PAGE_AUDIO` · `PAGE_SETTINGS` · **`PAGE_PLANS`** · **`PAGE_USAGE`**

- `PAGE_PLANS` — plan list (tile target)
- `PAGE_USAGE` — usage detail (v1 = OpenCode Go)

If the tip already has `PAGE_WIFI` / `PAGE_CAMERA`, append after those. `PAGE_SETTINGS` is retained; on this tip Settings is off the menu (the Settings page can still open via the enum). On PR #7, Settings redirects to Home.

### Entrance animation

Every page rebuild plays an entrance animation on its widgets: `ui_entrance(obj, dist, delay)` (`ui_widgets.c`) fades the style opacity from 0 to 255 over 220 ms while dropping `translate_y` from `dist` back to 0, and `delay` is each widget's own start offset. It only changes the style opacity / translate and takes no part in layout, so the page's 200 ms refresh timer does not fight the animation for position. `ui_page_header()` already sets it up for the back button, the title and the colour bar; each page then adds it to its own cards, buttons and sliders in visual order: Home's four cards are staggered by 50 ms; Gallery / Audio / Settings as before. The four menu tiles also enter: `ui_entrance(button, 8, 40 + i * 55)` (`ui_menu.c` @ `31473a0`). Plans row / hairline at 40 / 60 ms; Usage status at 30 ms, window titles staggered 40+i×20 ms, Refresh at 120 ms.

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

The background is the user-provided wallpaper. This tip (`31473a0`) is **4 tiles** Home / Gallery / Audio / **Plans** (`menu_pages[]` / `icon-plans`).

| Pose | Layout (`ui_menu.c`) |
| --- | --- |
| Landscape | Four 66×66 bottom buttons, `LV_ALIGN_BOTTOM_MID`, x offsets `-111 / -37 / 37 / 111`, y `-12` |
| Portrait | 196×160 dock (`BOTTOM_MID`, y `-8`, radius 24, translucent); 2×2 inside, buttons 74×74, centre offsets `(±41, ±38)` |

Tap an icon to open its page. Navigation is touch-only: short and long presses of K0/K1/K2 do nothing, and there is no key-focus outline. Key edges are drained while the menu is visible so a pending key action cannot carry into a page opened by touch.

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

Opened from the main-menu tile (`ui_plans.c` @ `31473a0`). Header title **Plans**.

| Control | Behaviour |
| --- | --- |
| Row **OpenCode Go** + `>` | Tappable → `PAGE_USAGE` |
| Trailing summary | Cache → rolling `%`; no key → `No key`; key, no cache → `Offline` |
| Subtitle | `Usage windows` |
| Hairline | Under the row |

Header back / **K0 short** → main menu (wired in `ui_shell.c` @ `7fc6978`). Behaviour and privacy: [Usage](usage.md).

## Usage (OpenCode Go detail)

Opened from Plans (`ui_usage.c` @ `31473a0`). Header title **OpenCode Go**.

| Area | Content |
| --- | --- |
| Status | `No key` / `Online - updated` / `Auth failed` / `Forbidden` / `Offline - cache` / `Offline` |
| Three windows | **Rolling (5h)** / **Weekly** / **Monthly**: trailing `%` (`--` if empty), full-width ×6 px bar; portrait shows `resetsAt` (`—` if empty); landscape hides the timestamp |
| Bottom trio | **Refresh** (primary; 5 s cooldown toast `Wait 5s…`) · **Set key** · **Clear** |
| Toast | e.g. `Refreshing…` / `Updated` / `Key via SoftAP (TODO)` / `Key cleared` |
| Footnote | `Key stored on device · never shown in full` |

On enter: paint cache first; if a key is present, try `opencode_go_fetch` (keep cache if STA fails — this tip has no Wi‑Fi STA API yet). **Set key** still only toasts `Key via SoftAP (TODO)` (Captive not wired); **Clear** calls `usage_store_clear_key`. Host strong symbols live in `simulator/host/host_usage_store.c` (`7fc6978`; optional `BOX3_SIM_USAGE_KEY` seed; weak stubs removed). The screen never shows the full key. Header back / **K0 short** → Plans (wired @ `7fc6978`). See [Usage](usage.md).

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
- `components/ui/src/ui_plans.c` (`31473a0`)
- `components/ui/src/ui_usage.c` (`31473a0` / `7fc6978`)
- `components/ui/src/ui_widgets.c`
- `components/plan_monitor/` — HTTP / parse / NVS; see [Usage](usage.md)
- `simulator/host/host_usage_store.c` — host `usage_store_*` (`7fc6978`)
