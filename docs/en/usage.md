# Plans / OpenCode Go usage

[中文](../用量.md) · [Overview](../../README.md)

This PR depends on Wi-Fi #6, including Camera #5 and Home/Settings #7. Menu: Home, Gallery, Audio, Camera, Plans. Wi-Fi lives in Home. Page ids 0..4 are preserved; Camera=5, Wi-Fi=6, Plans=7, Usage=8.

Set key starts the SoftAP and opens Wi-Fi. Connect a phone to the displayed hotspot and submit the API key through the portal. On first setup, submit the key before connecting the device to a network; with saved credentials, AP and STA run together. After STA connects, the hotspot stays up for at least two more minutes, or until the remaining provisioning countdown if that is longer. It does not close three seconds after connect. Keys live in one NVS slot, `k_opencode_go` in namespace `box3_pm`, independent of Wi-Fi and settings. Saving again for the same plan replaces that key and drops the previous usage cache; a fetch still running with the old key is aborted and its result is not stored.

## Thread contract

main calls plan_monitor_start. UI only enqueues refresh/clear commands and reads plan_monitor_info snapshots. A worker owns HTTPS, parsing and NVS, checks STA connectivity and uses the mbedtls certificate bundle. The usage GET tries IPv4 first and tries IPv6 only after `ESP_ERR_HTTP_CONNECT`. Key submissions copy 8..256 printable ASCII bytes; temporary buffers are wiped. Request generations discard stale results after key changes or Clear. Workers never access LVGL. Page timers are destroyed with their pages.

Enter paints the cache, then requests a refresh. With a stored key and STA up, a successful fetch repeats every 15 minutes; a connect failure retries in about 30 seconds. The 15-second HTTP timeout never blocks navigation; Refresh has a five-second click interval. Missing/unknown windows show --. Landscape hides resetsAt; portrait retains it. The Plans row shows the Rolling percent when a snapshot exists, otherwise Offline, Auth failed or Forbidden. A failed refresh keeps cached numbers and the usage page reads `Offline - cache`; 401/403 show Auth failed/Forbidden. Clear deletes both key and cache. Unix timestamps are zero until the system has a valid clock; uptime is not stored as Unix time.

## Portal

POST /plan/key uses form fields token, plan=opencode_go and action=status|set|clear; set also supplies key. Host, session token and a 1024-byte body limit are enforced. The body is allocated on the heap so it does not sit on the httpd task stack. HTTP 200 returns `{"has_key","mask"}`; the mask is not the full key. The portal button submits after the keyboard closes and retries once on a dropped connection. Responses are not cached; full keys never appear in responses/logs.

Set key rotates the session token through `WIFI_CMD_PROV_NEW_SESSION` (the existing background command queue, executed by the Wi-Fi worker): the AP name, its password and connected clients stay unchanged, only the token and the session time are renewed. A plain `wifi_prov_start()` keeps its "already up means extend" behaviour. A successful `wifi_request()` only means the command was accepted, not that the new session is live; once the new token is published (observable via `GET /scan` or the portal page) the old token is rejected by `/plan/key` status/set/clear and by `/connect`. Token reads and writes are serialised through the `wifi_prov_token_copy()` snapshot so a handler streaming a response can never see a half-updated token; with no AP up the command is a normal session start. The new token is never logged or written to NVS or files.

The body is received under the same finite deadline as `/connect`: 5 s cumulative, 1 s per blocking read, 408 on expiry and no plan command is queued.

## Validation

The component depends on mbedtls; there is no separate esp_crt_bundle component.

On 2026-10-14 a board on COM11 stored a key and the usage request returned Rolling / Weekly / Monthly readings. The host simulator is no longer in this tree. Older simulator pass counts below are historical and do not describe the current tree. They were: ESP-IDF 5.5.5 build, test_plan_monitor.py 9 PASS / 0 FAIL, camera harness 12 PASS, Wi-Fi harness 15 PASS / 0 FAIL / 1 SKIP (QR pixels). This documentation update did not re-run those harnesses.

## Credentials at rest

The default `sdkconfig.defaults` enables neither NVS nor flash encryption, and `partitions.csv` has no NVS key partition. Wi-Fi SSID/password are stored as plaintext in `box3_wifi` (`ssid`/`pass`); the OpenCode Go API key is plaintext in `box3_pm` (`k_opencode_go`). Anyone able to read device flash may extract them. The defaults assume trusted physical custody. Portal tokens, masked UI values and RAM zeroing do not protect stored credentials.

Deployments requiring protection against physical reads must configure ESP-IDF 5.5.5 NVS/flash encryption, key protection, partitions and provisioning, then validate credential migration, reboot reads and upgrade/recovery. This change does not enable encryption, alter partitions or burn eFuses; device-bound obfuscation is not a substitute. Revoke the API key and change the Wi-Fi password after device loss. Forget/Clear logically deletes credentials but does not guarantee erasure of historical flash pages.
