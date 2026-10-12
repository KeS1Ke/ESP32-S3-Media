# Usage (Plans / OpenCode Go)

[中文](../用量.md) · **English**

[Back to overview](../../README.md) · [UI](ui.md)

This handbook covers **subscription usage monitoring**: main-menu tile **Plans** → plan list → first ship **OpenCode Go** detail only. The backend lives in `components/plan_monitor/`. Page layout belongs to `components/ui` (`ui_plans` / `ui_usage` @ `31473a0`); shell K0 and host `usage_store` @ Sanya `7fc6978`. SoftAP **Set key** remains TODO.

## Goals and non-goals

| Do | Do not (this stage) |
| --- | --- |
| First-class main-menu tile **Plans** | Home row “OpenCode ›” (rejected) |
| Pluggable list; OpenCode Go only for v1 | Real fetches for multiple plans in v1 |
| `GET https://opencode.ai/zen/go/v1/usage` + Bearer | Cookie scraping / invented history API |
| Key in NVS (own namespace); mask on screen/logs | Plaintext key on SD, compile-time macros, full key in logs/screenshots/fixtures |
| Fetch requires Wi‑Fi STA connected | Cherry-pick full camera / wifi onto this branch |

## Menu tile counts (merge matrix)

Branch `feat/opencode-usage` currently sits on `origin/main` (still has a standalone Settings tile). **Product intent** follows the design; Settings folded into Home is [PR #7](https://github.com/KeS1Ke/ESP32-BOX3/pull/7):

| Tip | Main menu | After this module |
| --- | --- | --- |
| This tip @ `7fc6978` | **4 tiles** Home / Gallery / Audio / **Plans** (`PAGE_SETTINGS` enum kept, off-menu) | (already) |
| PR #7 `feat/home-settings` | **3 tiles** Home / Gallery / Audio | **4** … / **Plans** |
| PR #7 + Camera | **4** … / Camera | **5** … / Camera / **Plans** |

Recommended order: Plans is always the **last** tile. The menu opens `PAGE_PLANS` only — never put `PAGE_USAGE` on the menu.

## Pages and enums

| Symbol | Role |
| --- | --- |
| `PAGE_PLANS` | Plan list (tile target) |
| `PAGE_USAGE` | Selected-plan detail (v1 = OpenCode Go; later same page, different `plan_id`) |

**Append only** — do not renumber existing `PAGE_*` (including retained `PAGE_SETTINGS`). `ui_priv.h` @ `31473a0` appends `PAGE_PLANS` / `PAGE_USAGE`; `ui_show_page` calls `ui_create_plans` / `ui_create_usage`. Shell keys (`ui_shell.c` @ `7fc6978`): on Plans, K0 short → menu; on Usage, K0 short → Plans.

### Plans list (`ui_plans.c` @ `31473a0`)

- Title **Plans**
- Row **OpenCode Go** + `>` (tappable → Usage); trailing summary rolling `%` / `No key` / `Offline`; subtitle `Usage windows`; hairline under the row
- Future plans are registry-driven; unimplemented rows must not pretend to open

### Usage detail (`ui_usage.c` @ `31473a0`)

- Status: `Online - updated` / `Offline - cache` / `Offline` / `No key` / `Auth failed` / `Forbidden`
- Three windows: Rolling (5h) / Weekly / Monthly — `%`, 6 px bar; portrait shows `resetsAt` (`--` / `—` when empty); **landscape hides** the timestamp so it does not overlap the bottom buttons
- Bottom: **Refresh** (primary; 5 s cooldown) · **Set key** · **Clear**
- Toasts: `Refreshing…` / `Updated` / `Key via SoftAP (TODO)` / `Key cleared`, etc.
- Footnote: `Key stored on device · never shown in full`
- Back → Plans → menu

Landscape window strip ~28 px tall (`btn_y=-28`) with **`resetsAt` hidden**; portrait ~48 with timestamps kept; button width `(content_w - 16) / 3`.

## Component `plan_monitor`

Public header: `components/plan_monitor/include/plan_monitor.h`.

| API | Role |
| --- | --- |
| `opencode_go_fetch` | HTTPS GET `/zen/go/v1/usage` with Bearer; caller must ensure STA is up |
| `opencode_go_parse_body` | Parse `usage.rolling\|weekly\|monthly` `status` / `percent` / `resetsAt` (host-testable) |
| `usage_store_*` | NVS ns `box3_pm`: per-`plan_id` key/cache; `has` / `get` / `set` / `clear` / `mask` |
| `plan_monitor_secure_zero` | Wipe sensitive buffers after use |

Result enum: `OPENCODE_GO_OK` / `NO_KEY` / `AUTH` (401) / `FORBIDDEN` (403) / `HTTP` / `PARSE`. Default timeout `CONFIG_PLAN_MONITOR_OPENCODE_TIMEOUT_MS=15000` (`sdkconfig.defaults`).

IDF dependencies (not vendored third-party source in this repo): `esp_http_client`, `esp-tls`, `esp_crt_bundle`, `json` (cJSON), `nvs_flash`. TLS **must** verify the certificate bundle; no cleartext HTTP fallback.

## Keys and privacy

1. **Ingress (design for v1):** SoftAP Captive single-field paste (reuse/mirror the Wi‑Fi portal). **Usage Set key still toasts `Key via SoftAP (TODO)`** — Captive not wired until `feat/wifi` (PR #6); until then only `usage_store_set_key` / host `BOX3_SIM_USAGE_KEY` — no on-screen keyboard, no SD file, no compile-time key.
2. **Screen:** never show the full key; `usage_store_mask_key` → `••••` + last 4 chars (or `••••` alone if shorter).
3. **Logs:** only `plan=opencode_go fetch ok …` / `auth_failed` / `http=%d` and similar — **never** Authorization, key, or response body.
4. **Simulator:** fake usage / fake keys; fixture JSON must not contain real secrets (see below).

## Host simulator and fixtures (`7cb9db0`)

Shirley landed `simulator/fixtures/` + `simulator/host/host_plan_monitor.c` + `test_opencode_parse`.

| Fake key (host only) | Behaviour |
| --- | --- |
| (empty) | `OPENCODE_GO_NO_KEY`; no fixture read |
| `test-key` | Loads `usage_ok.json` by default; runs real `opencode_go_parse_body` |
| `test-key-auth` | `OPENCODE_GO_AUTH` |
| `test-key-forbidden` | `OPENCODE_GO_FORBIDDEN` |

Other fixtures: `usage_rate_limited.json` / `usage_partial.json` / `usage_malformed.json`. Env: `BOX3_SIM_USAGE=ok|rate_limited|partial|auth|forbidden|nokey`; `BOX3_SIM_USAGE_JSON=<path>` overrides the ok-path file. **No production keys.**

`test_opencode_parse` feeds those JSON bodies into the **same** device `opencode_go_parse.c` (`opencode_go_parse_body`) — not a fake parser.

Host `usage_store_*`: `simulator/host/host_usage_store.c` (`7fc6978`) is on `build_sim.sh` / `.bat`; optional `BOX3_SIM_USAGE_KEY` seed (logs length only). UI weak stubs removed. Shirley `b6d6a05`: `SIM_SRCS` includes `ui_plans.c` / `ui_usage.c`, `gen_assets` ICONS includes plans, shell `#include` hacks cleared; menu asserts 4 tiles Home / Gallery / Audio / Plans. `sim_ctl` / PROTOCOL page ids: **Plans=5**, **Usage=6** (matches append-only `ui_page_t`).

## Polling and offline (intent)

| Scene | Behaviour |
| --- | --- |
| Enter Usage with STA + key | Fetch immediately; paint cache first if present |
| Stay on detail | ~60 s auto-refresh (Kconfig); manual Refresh + cooldown |
| Plans only | v1 does not force a full-table fetch |
| Background | Off by default in v1 |
| No STA | No HTTP; Offline + cache |
| No key | Windows show `--`; primary action Set API key |
| 401/403 | Auth failed; **do not** auto-Clear |

## Acceptance (after UI + Wi‑Fi land)

1. Plans tile present; tile count 4 or 5 per the matrix; old `PAGE_*` values unchanged.
2. No key → no outbound request; with key and STA → three windows show % or a clear error state.
3. Serial logs contain no `Bearer` / full-key substrings.
4. After SoftAP write, NVS has the key; Clear returns to no-key.

## Related code

- `components/plan_monitor/` — HTTP + parse + NVS (`468acf4`, `87145d0`)
- `simulator/fixtures/` + `host_plan_monitor.c` + `test_opencode_parse` — Shirley `7cb9db0`
- `simulator/host/host_usage_store.c` — host `usage_store_*` (Sanya `7fc6978`)
- `components/ui/src/ui_plans.c` / `ui_usage.c` / `ui_menu.c` — Lucchini `31473a0`
- `components/ui/src/ui_shell.c` — K0 Plans→menu, Usage→Plans (`7fc6978`)
- `simulator/` menu asserts + SIM_SRCS + `sim_ctl` page ids 5/6 — Shirley `b6d6a05`
- SoftAP Captive key inject — **still TODO** (needs Wi‑Fi merge)
