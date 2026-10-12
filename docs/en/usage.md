# Usage (Plans / OpenCode Go)

[中文](../用量.md) · **English**

[Back to overview](../../README.md) · [UI](ui.md)

This handbook covers **subscription usage monitoring**: main-menu tile **Plans** → plan list → first ship **OpenCode Go** detail only. The backend lives in `components/plan_monitor/`. Page layout belongs to `components/ui` (`ui_plans` / `ui_usage`). **Until Lucchini posts a commit hash**, this handbook states product intent and enum policy only — no pixel coordinates from uncommitted WIP; sync control descriptions after her hash.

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
| PR #7 `feat/home-settings` | **3 tiles** Home / Gallery / Audio | **4** … / **Plans** |
| PR #7 + Camera | **4** … / Camera | **5** … / Camera / **Plans** |
| This branch alone vs main (before #7) | Tip source still has Settings tile | **Product intent:** last tile becomes Plans → **4 tiles** Home / Gallery / Audio / Plans (`PAGE_SETTINGS` enum kept); exact geometry waits on Lucchini’s commit hash |

Recommended order: Plans is always the **last** tile. The menu opens `PAGE_PLANS` only — never put `PAGE_USAGE` on the menu.

## Pages and enums

| Symbol | Role |
| --- | --- |
| `PAGE_PLANS` | Plan list (tile target) |
| `PAGE_USAGE` | Selected-plan detail (v1 = OpenCode Go; later same page, different `plan_id`) |

**Append only** — do not renumber existing `PAGE_*` (including retained `PAGE_SETTINGS`). On this tip `ui_priv.h` does not yet append the enums; `ui_shell.c` has TODOs for Lucchini’s `ui_create_plans` / `ui_create_usage`. Shell key contract (Sanya’s comments): on Plans, K0 short → menu; on Usage, K0 short → Plans.

### Plans list (intent)

- Title **Plans**
- Row **OpenCode Go ›** (tappable); optional summary `62%` / `No key` / `Offline` when cached
- Future plans are registry-driven; unimplemented rows must not pretend to open

### Usage detail (intent)

- Status line: `Online · updated …` / `Offline · cache …` / `No key` / `Auth failed`
- Three windows: Rolling (5h) / Weekly / Monthly — %, bar, `resetsAt`
- Actions: Refresh; Set API key / Clear key
- Privacy footnote: `Key stored on device · never shown in full`
- Back → Plans → menu

Widget geometry and entrance delays wait for Lucchini’s commit before line-number sync.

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

1. **Ingress (design for v1):** SoftAP Captive single-field paste (reuse/mirror the Wi‑Fi portal). **Captive key injection is still TODO on this branch** until `feat/wifi` (PR #6) merges; until then only `usage_store_set_key` writes keys — no on-screen keyboard, no SD file, no compile-time key.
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

`test_opencode_parse` feeds those JSON bodies into the **same** device `opencode_go_parse.c` (`opencode_go_parse_body`) — not a fake parser. Menu Plans-tile assertions wait until Lucchini’s UI commit.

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
- `components/ui/src/ui_plans.c` / `ui_usage.c` / menu tile + shell `PAGE_*` wiring — **waiting on Lucchini’s commit hash** (uncommitted WIP is not documented as geometry)
- SoftAP Captive key inject — **waiting on Wi‑Fi merge + shell wiring**
