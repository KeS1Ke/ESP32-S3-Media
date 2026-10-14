# Plans / OpenCode Go usage

[中文](../用量.md) · [Overview](../../README.md)

This PR depends on Wi-Fi #6, including Camera #5 and Home/Settings #7. Menu: Home, Gallery, Audio, Camera, Plans. Wi-Fi lives in Home. Page ids 0..4 are preserved; Camera=5, Wi-Fi=6, Plans=7, Usage=8.

Set key starts the SoftAP and opens Wi-Fi. Connect a phone to the displayed hotspot and submit the API key through the portal. On first setup, submit the key before connecting the device to a network; with saved credentials, AP and STA run together. Keys/cache use NVS box3_pm, independently of Wi-Fi and settings.

## Thread contract

main calls plan_monitor_start. UI only enqueues refresh/clear commands and reads plan_monitor_info snapshots. A worker owns HTTPS, parsing and NVS, checks STA connectivity and uses the mbedtls certificate bundle. Key submissions copy 8..256 printable ASCII bytes; temporary buffers are wiped. Request generations discard stale results after key changes or Clear. Workers never access LVGL. Page timers are destroyed with their pages.

Enter paints cache before requesting a refresh. The 15-second HTTP timeout never blocks navigation; Refresh has a five-second click interval. Missing/unknown windows show --. Landscape hides resetsAt; portrait retains it. Offline responses retain cache; 401/403 show Auth failed/Forbidden. Clear deletes both key and cache. Unix timestamps are zero until the system has a valid clock; uptime is not stored as Unix time.

## Portal

POST /plan/key uses form fields token, plan=opencode_go and action=status|set|clear; set also supplies key. Host, session token and a 1024-byte body limit are enforced. HTTP 200 accepts a command; poll status for completion. Status contains only has_key and a mask. Responses are not cached; full keys never appear in responses/logs.

Set key rotates the session token through `WIFI_CMD_PROV_NEW_SESSION` (the existing background command queue, executed by the Wi-Fi worker): the AP name, its password and connected clients stay unchanged, only the token and the session time are renewed. A plain `wifi_prov_start()` keeps its "already up means extend" behaviour. A successful `wifi_request()` only means the command was accepted, not that the new session is live; once the new token is published (observable via `GET /scan` or the portal page) the old token is rejected by `/plan/key` status/set/clear and by `/connect`. Token reads and writes are serialised through the `wifi_prov_token_copy()` snapshot so a handler streaming a response can never see a half-updated token; with no AP up the command is a normal session start. The new token is never logged or written to NVS or files.

The body is received under the same finite deadline as `/connect`: 5 s cumulative, 1 s per blocking read, 408 on expiry and no plan command is queued.

## Validation

ESP-IDF 5.5.5 firmware and Linux simulator build successfully. Parser tests include null, scalar, empty and invalid windows. test_plan_monitor.py uses a 1.5-second fake fetch to cover portal validation, navigation during fetch, Clear/stale results, maximum key length, authentication failure and key-free logs: 9 PASS. The integrated camera harness has 12 PASS; Wi-Fi has 15 PASS / 0 FAIL / 1 SKIP (QR pixel check). Windows source lists are updated, but MSVC compilation, hardware/phone acceptance and real OpenCode API calls are unverified.
