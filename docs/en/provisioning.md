# On-device Wi-Fi setup

Wi-Fi setup is performed entirely on the ESP32 screen. Subscription keys are configured in the paired phone dashboard ([Mobile control](mobile-control.md)), separate from device-side provisioning.

## Join a network

1. Open **Home → Wi-Fi**, enable the radio, and wait for the automatic scan or tap **Scan**.
2. Select a network from the scrollable list. It shows SSID, WPA/Open and RSSI, sorted by signal strength, with the strongest record per SSID (up to 24 visible entries).
3. For secured networks, use the touch keyboard to enter an 8–63-byte password. Uppercase, lowercase, digits, symbols and backspace are available. Passwords are masked; the eye button toggles visibility. Tap **Connect** or keyboard confirmation. Open networks require no password but still require confirmation.
4. Successful connection displays SSID/IP and saves credentials for reconnect. Failed authentication does not replace the previous saved network. A storage failure is shown separately from successful connectivity; reconnect to retry saving.
5. **Cancel** returns to the list; closing Wi-Fi or leaving/rebuilding the page clears the input. **Forget** deletes saved credentials.

The ESP32-S3 supports 2.4 GHz. Use a phone hotspot's compatibility/2.4 GHz mode. This flow lists open and WPA/WPA2/WPA3 Personal networks; hidden SSIDs, WEP and enterprise authentication are not supported. UTF-8 SSIDs are retained, but the device font may not render every character.

K1/K2 move through results and K0 selects/submits. Password entry uses touch; long K0 retains the existing back action. Layout uses current screen dimensions; rotation rebuilds the page and discards unsubmitted passwords.

With no saved credentials, startup stays in STA mode and waits for on-device setup. It no longer automatically starts a provisioning hotspot, and respects a saved radio-off setting. Scan, connect and NVS work run outside LVGL. Explicit scanning can cancel ongoing reconnect attempts without erasing saved credentials. Queue/scan failures offer retry.

The Wi-Fi stack itself starts only when the saved module mask has Setting or Plans enabled. With both off, boot logs `Wi-Fi skipped: Setting and Plans are disabled`: there is no radio, no Wi-Fi page and therefore no on-device network setup, and the phone dashboard has no network to reach (the remote-control worker still starts). Module changes take effect after **Modules → Restart now**. With every module off, a measured boot reached the menu with `Free PSRAM heap: 8,371,328` bytes versus `8,141,304` with all modules on (+230,024 B ≈ 225 KiB); per-module savings were not measured.

## Subscription keys: moved to phone control

Since ADR 0002 the OpenCode Go key is configured only in the paired phone dashboard (`GET /api/plans`, `POST /api/plans/{id}/key|clear` on port 8080; see [Mobile control](mobile-control.md)). The legacy hotspot web page accepts neither Wi-Fi passwords nor keys: `POST /connect` and `POST /plan/key` always answer `410 Gone` and close the connection, and the portal page only shows the "configuration moved to phone control" notice; the device Plans/Usage pages no longer offer Set key / Clear. The hotspot session machinery (random token, random AP password, countdown) remains in `components/wifi`, but no current UI entry starts a hotspot; if a session exists, the Wi-Fi page covers it with a QR panel (Join QR / Web QR toggle, hotspot name, password, countdown, and `Close` to stop it).

## Phone remote control and validation

After connecting to a hotspot/router, use **Phone control** and `http://<device-IP>:8080`, as described in [mobile control](mobile-control.md). This is separate from the password keyboard and key portal. Phone hotspot isolation may prevent access.

Run `python3 tests/run_wifi_tests.py` for host tests of production queue, credential-copy/cleanup, validation, busy/error paths, scan state, reconnect cancellation and deferred persistence. Voice and remote regressions also apply. The current changes compiled on 2026-10-20 (`ninja -C build`, exit 0) but were not flashed. Touch input, QR recognition, orientation layout, real radio behavior and hotspot compatibility still require hardware validation.

## Host simulator

This repository no longer contains `simulator/`. The endpoints, Host checks and token rules above are the ones in on-device `components/wifi`. The old `127.0.0.1:8732` server, `wifi clock` and `simulator/PROTOCOL.md` cannot be run from this tree.

## Licences
lwIP (BSD-3-Clause) and the Nayuki QR Code generator bundled in LVGL `lv_qrcode` (MIT); see `assets/LICENSING.md`.

## Interface details (from Aila's de2fc13 contract)
- `POST /connect` and `POST /plan/key`: always `410 Gone`, and the socket is closed afterwards (not reused with an unread body).
- `GET /status`: `{"state":"waiting|connecting|connected|failed","ip":"..","reason":"auth|no_ap|timeout|other|"}`; no Host check; never includes the token.
- `GET /scan`: `{"aps":[{"ssid","rssi","secure"}],"token"}`; at least 10 s between rescans.
- `/` and `/scan` require Host to be `192.168.4.1` or `192.168.4.1:80`; `/status` has no Host check; `/connect` and `/plan/key` answer 410 unconditionally.
- The token is regenerated from the hardware RNG on every AP start and compared in constant time; the web flow no longer submits a Wi-Fi password (no parsing path exists); the AP password is randomly generated and never written to NVS or files; neither password nor token is logged.
- Portal page `components/wifi/web/portal.html`: ≤ 8 KB, Chinese, no external resources, only the "configuration moved to phone control" notice.
- The old simulator server on port 8732 left with `simulator/`.

## Verification status
On 2026-10-14 the then-current firmware was flashed on COM11: the portal could store an OpenCode Go key, and the hotspot did not close immediately after STA connects. That is a historical record — the portal in the current tree only shows the notice page, and keys are configured in the phone dashboard. Captive-portal screenshots per OS are still missing.

## Credentials at rest

The default `sdkconfig.defaults` enables neither NVS nor flash encryption, and `partitions.csv` has no NVS key partition. Wi-Fi SSID/password are stored as plaintext in `box3_wifi` (`ssid`/`pass`); the OpenCode Go API key is plaintext in `box3_pm` (`k_opencode_go`). Anyone able to read device flash may extract them. The defaults assume trusted physical custody. Portal tokens, masked UI values and RAM zeroing do not protect stored credentials.

Deployments requiring protection against physical reads must configure ESP-IDF 5.5.5 NVS/flash encryption, key protection, partitions and provisioning, then validate credential migration, reboot reads and upgrade/recovery. This change does not enable encryption, alter partitions or burn eFuses; device-bound obfuscation is not a substitute. Revoke the API key and change the Wi-Fi password after device loss. Forget/Clear logically deletes credentials but does not guarantee erasure of historical flash pages.
