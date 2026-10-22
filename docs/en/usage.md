# Plans / OpenCode Go usage

[中文](../用量.md) · [Overview](../../README.md)

This PR depends on Wi-Fi #6, including Camera #5 and Home/Settings #7. The main menu has seven entries: Setting, Gallery, Video, Audio, Camera, Plans and Modules. Wi-Fi lives on Setting (shown as Home). Page ids 0..4 are preserved; Camera=5, Wi-Fi=6, Plans=7, Usage=8, Video=9, Modules=10.

First configure Wi-Fi entirely on the device via Home → Wi-Fi: scan, select and enter the password with the screen keyboard. Since ADR 0002, subscription keys are configured only in the paired phone dashboard ([Mobile control](mobile-control.md)); the device Plans page is view-and-refresh only and the legacy hotspot endpoints are gone (`POST /plan/key` always answers 410). Keys live in one NVS slot, `k_opencode_go` in namespace `box3_pm`, independent of Wi-Fi and settings. Saving again for the same plan replaces that key and drops the previous usage cache; a fetch still running with the old key is aborted and its result is not stored. A queued request (202) is not a saved key: the dashboard shows the pending write, the actual NVS result and the usage query result separately, and a stored key is never echoed.

## Thread contract

main calls plan_monitor_start only when the Plans module is enabled at boot. The device UI only enqueues refresh commands and reads plan_monitor_info snapshots. A worker owns HTTPS, parsing and NVS, checks STA connectivity and uses the mbedtls certificate bundle. The usage GET tries IPv4 first and tries IPv6 only after `ESP_ERR_HTTP_CONNECT`. The paired phone enqueues set/clear through the remote_control subscription API; submissions copy 8..256 printable ASCII bytes and temporary buffers are wiped. Request generations discard stale results after key changes or Clear. Workers never access LVGL. Page timers are destroyed with their pages. When Plans is disabled the monitor never starts: there is no 1 s scheduler timer, no NVS cache read and no background HTTPS refresh, and `/api/plans` actions from the phone report an error.

Enter paints the cache, then requests a refresh. With a stored key and STA up, a successful fetch repeats every 15 minutes; a connect failure retries in about 30 seconds. The 15-second HTTP timeout never blocks navigation; Refresh has a five-second click interval. Missing/unknown windows show --. Landscape hides resetsAt; portrait retains it. The Plans row shows the Rolling percent when a snapshot exists, otherwise Offline, Auth failed or Forbidden. A failed refresh keeps cached numbers and the usage page reads `Offline - cache`; 401/403 show Auth failed/Forbidden. Clearing moved to the phone dashboard: it deletes both key and cache in the background. Unix timestamps are zero until the system has a valid clock; uptime is not stored as Unix time.

## Retired hotspot endpoints and the current configuration surface

The legacy hotspot configuration entry points were removed with ADR 0002: `POST /plan/key` and `POST /connect` always answer 410 and the portal page is informational only. The supporting code (`wifi_plan_key_form`, `wifi_plan_key_register`, `WIFI_CMD_PROV_NEW_SESSION`, form/URL parsing) was deleted.

The only subscription configuration surface is the phone dashboard (`GET /api/plans`, `POST /api/plans/{id}/key|clear` on port 8080): it reuses the paired bearer token and Host/Origin checks; a key body that does not arrive within about two seconds answers 408 (socket closed, pairing stays valid); a queued request answers 202. The state JSON carries only `has_key`, `key_pending`, `key_error` and the usage query `result` — no key or mask. See [Mobile control](mobile-control.md).

## Validation

The component depends on mbedtls; there is no separate esp_crt_bundle component.

On 2026-10-14 a board on COM11 stored a key and the usage request returned Rolling / Weekly / Monthly readings. The host simulator is no longer in this tree. Older simulator pass counts below are historical and do not describe the current tree. They were: ESP-IDF 5.5.5 build, test_plan_monitor.py 9 PASS / 0 FAIL, camera harness 12 PASS, Wi-Fi harness 15 PASS / 0 FAIL / 1 SKIP (QR pixels). This documentation update did not re-run those harnesses.

## Credentials at rest

The default `sdkconfig.defaults` enables neither NVS nor flash encryption, and `partitions.csv` has no NVS key partition. Wi-Fi SSID/password are stored as plaintext in `box3_wifi` (`ssid`/`pass`); the OpenCode Go API key is plaintext in `box3_pm` (`k_opencode_go`). Anyone able to read device flash may extract them. The defaults assume trusted physical custody. Portal tokens, masked UI values and RAM zeroing do not protect stored credentials.

Deployments requiring protection against physical reads must configure ESP-IDF 5.5.5 NVS/flash encryption, key protection, partitions and provisioning, then validate credential migration, reboot reads and upgrade/recovery. This change does not enable encryption, alter partitions or burn eFuses; device-bound obfuscation is not a substitute. Revoke the API key and change the Wi-Fi password after device loss. Forget/Clear logically deletes credentials but does not guarantee erasure of historical flash pages.
