# Wi-Fi provisioning (SoftAP + web page)

> Source: `ESP32-BOX3-wifi-design.md` v2.0 and the frozen `components/wifi/include/wifi.h` (API v2).
> The **only** provisioning method is the hotspot web page: no on-screen keyboard, no scan list on the device, no `wifi.txt` import from SD.
> Items marked "to be confirmed on hardware" are not specified by the design or not yet verified.

## 1. When provisioning starts
- At boot, if `wifi_init()` finds no credentials in NVS it calls `wifi_prov_start()` automatically.
- Manually: Home → Wi-Fi ›, then the button (or K0 short press). The button reads "Set up Wi-Fi" when disconnected and "Set up new network" when connected. Allowed while connected too (APSTA; the current link stays up until the new credentials succeed).
- Repeated failures with saved credentials do **not** open the hotspot; the page shows `Connection failed - tap Set up`.

## 2. Keys
| Key | Action |
|---|---|
| K0 short | Toggle Set up / Stop |
| K0 long | Back to menu; the hotspot **stays on** (only Stop / timeout / success close it) |
| K1 / K2 | When connected, switch between "Set up" and "Forget"; no action when not connected |

## 3. Screen
- While provisioning: QR code (120×120 in landscape, 104×104 in portrait), AP name and password in large text, countdown, status line (`Waiting for phone...` / `Phone connected` / `Connecting to "..."` / `Done - hotspot closed` / `Failed - retry on phone`), "Stop". Side by side in landscape, stacked in portrait.
- QR payload `WIFI:T:WPA;S:BOX3-XXXX;P:xxxxxxxx;;` — scan to join.
- While provisioning, the status bar keeps the three signal bars and blinks them in the accent colour. There is no separate hotspot icon.

## 4. Hotspot parameters
- SSID `BOX3-XXXX` (XXXX = last 2 bytes of the STA MAC in hex; prefix from Kconfig `WIFI_PROV_AP_PREFIX`).
- WPA2-PSK; a random 8-character password per session (no 0/O/1/l/I), shown **only on screen**, never logged or stored in NVS.
- Channel follows STA (1 if not connected); max 2 clients (`WIFI_PROV_MAX_CLIENTS`); gateway 192.168.4.1.

## 5. On the phone
1. Scan the QR code, or join `BOX3-XXXX` with the password on screen.
2. The OS detects the captive portal and opens the setup page (DNS hijack + DHCP option 114 carrying `http://192.168.4.1/`, RFC 8910). If it doesn't, open `http://192.168.4.1/` manually.
3. Pick an SSID (or type a hidden one), enter its password, submit. The same page has an OpenCode Go key field below; saving the key is a separate request from connecting.
4. "Connected, IP x.x.x.x" means Wi-Fi succeeded. The hotspot does not close about 3 s later: it stays up for at least two more minutes, or until the remaining provisioning countdown if that is longer, so the phone can submit the key. On failure the page shows the reason and the hotspot stays up for another try. The key button changes to a saving state, then a mask, queued, or an error.

Screenshot slots per OS (to be captured on hardware): iOS / Android / Windows / macOS.

## 6. Auto-shutdown
The hotspot and its HTTP and DNS services stop when the post-connect key window ends (at least two minutes after STA connects, or the remaining `WIFI_PROV_TIMEOUT_S` countdown, whichever is later), on Stop, or after 5 failed submissions in one session. Before a successful STA connection, five minutes without success still closes the hotspot.

## 7. Security
- Each `wifi_prov_start()` generates a 16-byte random hex token embedded in the page; `POST /connect` without the right token gets 403. The `Host` header must be `192.168.4.1` or `192.168.4.1:80`.
- Logs show the SSID only; the password is printed as `pass=***` and its buffer is `memset` to zero right after the HTTP handler.
- HTTP only, no HTTPS.
- Known limitation: NVS is not encrypted, so credentials are stored in plain text (flash encryption is a separate decision).

## 8. Web endpoints (port 80)
`GET /` setup page (token, Wi-Fi form, and the OpenCode Go key field) · `GET /scan` scan results JSON (cached 10 s) · `POST /connect` (`ssid`, `pass`, `token`; returns 202) · `POST /plan/key` (`token`, `plan`, `action`, and `key` for set; returns 200 with has_key/mask) · `GET /status` state JSON (polled every second until connected or failed) · probe paths and anything else: 302 → `/`. Limits: ssid ≤ 32 bytes, pass 8–63 or empty, `/connect` body ≤ 256 B, `/plan/key` body ≤ 1024 B. The page stays within 8 KB.

Note: the ESP32-S3 has one radio; in APSTA the hotspot follows the router's channel, so the phone may drop briefly while a connection is tested, and scans briefly interrupt the hotspot.

## 9. Host simulator

This repository no longer contains `simulator/`. The endpoints, Host checks and token rules above are the ones in on-device `components/wifi`. The old `127.0.0.1:8732` server, `wifi clock` and `simulator/PROTOCOL.md` cannot be run from this tree.

## 10. Licences
lwIP (BSD-3-Clause) and the Nayuki QR Code generator bundled in LVGL `lv_qrcode` (MIT); see `assets/LICENSING.md`.

## 11. Interface details (from Aila's de2fc13 contract)
- `POST /connect` codes: 202 accepted; 403 bad token or Host; 400 bad input; 409 already connecting; 413 body > 256 B. Empty `pass` means an open network.
- `GET /status`: `{"state":"waiting|connecting|connected|failed","ip":"..","reason":"auth|no_ap|timeout|other|"}`; no Host check; never includes the token.
- `GET /scan`: `{"aps":[{"ssid","rssi","secure"}],"token"}`; at least 10 s between rescans.
- `/`, `/connect`, `/scan` and `/plan/key` require Host to be `192.168.4.1` or `192.168.4.1:80`.
- The token is regenerated from the hardware RNG on every AP start and compared in constant time; the password is zeroed after parsing and never echoed; the AP password is never written to NVS or files; neither password nor token is logged.
- Setup page `components/wifi/web/portal.html`: ≤ 8 KB, Chinese/English, no external resources. It contains both the Wi-Fi form and the OpenCode Go key field.
- The old simulator server on port 8732 left with `simulator/`.

## 12. Verification status
On 2026-10-14 the current firmware was flashed on COM11: the phone portal can store an OpenCode Go key, and the hotspot does not close immediately after STA connects. Captive-portal screenshots per OS are still missing.

## Credentials at rest

The default `sdkconfig.defaults` enables neither NVS nor flash encryption, and `partitions.csv` has no NVS key partition. Wi-Fi SSID/password are stored as plaintext in `box3_wifi` (`ssid`/`pass`); the OpenCode Go API key is plaintext in `box3_pm` (`k_opencode_go`). Anyone able to read device flash may extract them. The defaults assume trusted physical custody. Portal tokens, masked UI values and RAM zeroing do not protect stored credentials.

Deployments requiring protection against physical reads must configure ESP-IDF 5.5.5 NVS/flash encryption, key protection, partitions and provisioning, then validate credential migration, reboot reads and upgrade/recovery. This change does not enable encryption, alter partitions or burn eFuses; device-bound obfuscation is not a substitute. Revoke the API key and change the Wi-Fi password after device loss. Forget/Clear logically deletes credentials but does not guarantee erasure of historical flash pages.
