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
3. Pick an SSID (or type a hidden one), enter its password, submit.
4. "Connected, IP x.x.x.x" means success; the hotspot closes about 3 s later. On failure the page shows the reason and the hotspot stays up for another try.

Screenshot slots per OS (to be captured on hardware): iOS / Android / Windows / macOS.

## 6. Auto-shutdown
The hotspot and its HTTP and DNS services stop on: success (after 3 s), 5 minutes without success (`WIFI_PROV_TIMEOUT_S=300`), Stop, or 5 failed submissions in one session.

## 7. Security
- Each `wifi_prov_start()` generates a 16-byte random hex token embedded in the page; `POST /connect` without the right token gets 403. The `Host` header must be `192.168.4.1` or `192.168.4.1:80`.
- Logs show the SSID only; the password is printed as `pass=***` and its buffer is `memset` to zero right after the HTTP handler.
- HTTP only, no HTTPS.
- Known limitation: NVS is not encrypted, so credentials are stored in plain text (flash encryption is a separate decision).

## 8. Web endpoints (port 80)
`GET /` setup page (with token) · `GET /scan` scan results JSON (cached 10 s) · `POST /connect` (`ssid`, `pass`, `token`; returns 202) · `GET /status` state JSON (polled every second) · probe paths and anything else: 302 → `/`. Limits: ssid ≤ 32 bytes, pass 8–63 or empty, body ≤ 256 B.

Note: the ESP32-S3 has one radio; in APSTA the hotspot follows the router's channel, so the phone may drop briefly while a connection is tested, and scans briefly interrupt the hotspot.

## 9. Simulator
- On the host, `wifi_prov_start()` starts a local HTTP server at **127.0.0.1:8732** with the same routes and the same `portal.html`; no DNS hijack, but probe paths still return 302.
- Commands: `wifi prov start|stop`, `wifi prov newsession` (the same command queue the UI Set key uses: with the AP already up it rotates the session token, see `docs/en/usage.md`), `wifi prov seed <n>` (fixed RNG, reproducible AP name/password), `wifi clock +<s>` (advance the timeout). `wifi aps` / `wifi drop` / `wifi rssi` remain; `wifi import` is removed.
- The simulated NVS only XORs and hex-encodes values; that is not encryption, matching the unencrypted NVS on hardware. Status bits are in `simulator/PROTOCOL.md` v1.2: bits 2–4 Wi-Fi state, 5–6 signal bars, 7–9 provisioning state.
- Frame flag bits: see `simulator/PROTOCOL.md` (owned by the simulator maintainer).

## 10. Licences
lwIP (BSD-3-Clause) and the Nayuki QR Code generator bundled in LVGL `lv_qrcode` (MIT); see `assets/LICENSING.md`.

## 11. Interface details (from Aila's de2fc13 contract)
- `POST /connect` codes: 202 accepted; 403 bad token or Host; 400 bad input; 409 already connecting; 413 body > 256 B. Empty `pass` means an open network.
- `GET /status`: `{"state":"waiting|connecting|connected|failed","ip":"..","reason":"auth|no_ap|timeout|other|"}`; no Host check; never includes the token.
- `GET /scan`: `{"aps":[{"ssid","rssi","secure"}],"token"}`; at least 10 s between rescans.
- `/`, `/connect` and `/scan` require Host to be `192.168.4.1` or `192.168.4.1:80`.
- The token is regenerated from the hardware RNG on every AP start and compared in constant time; the password is zeroed after parsing and never echoed; the AP password is never written to NVS or files; neither password nor token is logged.
- Setup page `components/wifi/web/portal.html`: ≤ 8 KB, Chinese/English, no external resources.
- The simulator's 8732 server accepts Host `127.0.0.1:8732` or `192.168.4.1`; any other Host gets 302 for GET and 403 for POST. `wifi clock` fast-forwards for timeout tests.

## 12. Verification status
Firmware provisioning has **not** yet been through `idf.py build` or a real-phone test; the behaviour above comes from the design and the code contract and is to be confirmed on hardware (including captive-portal pop-up per OS and screenshots).
