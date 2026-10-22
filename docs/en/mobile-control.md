# Mobile Wi-Fi control

[中文](../手机控制.md)

The ESP32 serves a responsive phone dashboard locally, with no app installation, cloud or CDN. It controls play/pause, previous/next, volume, offline voice recognition and the camera shutter, and polls actual device status. Explicit play opens Audio; leaving pauses playback and releases title resources.

## Phone-hotspot setup

Keep the ESP32 connected to your phone's hotspot. Enable **Setting → Phone control** on the device and open the exact address shown, including `http://` and `:8080`, in that phone's browser. The IP is dynamic; do not copy a fixed example subnet.

A hotspot host can usually reach its clients, but some Android/iOS implementations or isolation settings block this. Successful Internet access by the ESP32 does not prove local browser reachability. Check the displayed IP, HTTP/port, hotspot state and VPN/proxy settings. If blocked, join both devices to a router that permits local clients. Wi-Fi credentials are entered on the device screen (Setting → Wi-Fi → Scan → select → keyboard). Subscription keys are configured in the paired dashboard; the legacy hotspot no longer accepts keys.

Phone control is not module-gated: its worker starts at every boot, but it needs the network, and the Wi-Fi stack starts only when Setting or Plans is enabled. If boot skipped Wi-Fi (`Wi-Fi skipped: Setting and Plans are disabled`), enable Setting or Plans on the Modules page and tap **Restart now**; until then the dashboard is unreachable even though the server task exists.

## Pairing and controls

The device displays a six-digit **Code**. Enter it on the phone. Each enabled session pairs once with one browser; successful pairing hides the code. Tokens live in `sessionStorage` (or memory if unavailable). Restarting the device or toggling Phone control off/on invalidates old tokens and creates a new code. The page's sign-out clears its local token; re-pair by toggling the device switch.

Status refreshes every 1.5 seconds and pauses in a hidden tab. Commands show acceptance before actual status is read. Disconnection disables controls; recovery fetches a fresh snapshot. Timed-out commands are not automatically replayed because they may already have executed. Check state after reconnecting.

For capture, open Camera on the device and insert an SD card. Photos stay in `/sdcard/DCIM`; the website does not stream video, download images or delete files. Voice states reflect the actual worker. Switching off remote control prevents new submissions but does not cancel queued actions, pause music or disable voice.

## Transport and access

`components/remote_control` embeds the buildless page and serves it on port 8080 (HTTP control port 32769), separate from key-portal ports 80/32768. Lifecycle runs outside LVGL. It allows three client sockets, one-second send/receive timeouts and a bounded body reader.

- `GET /`: static page, valid local numeric Host required.
- `POST /api/pair`: plain-text six-digit code; returns a 128-bit hex bearer token. Five wrong codes lock attempts for 60 seconds. One pairing per enabled session.
- `GET /api/status`: authenticated numeric/boolean playback, SD, voice and capture snapshots.
- `POST /api/command`: authenticated plain-text allowlist: `play`, `pause`, `next`, `previous`, `volume=0..100`, `voice_on`, `voice_off`, `capture`. 202 means accepted, 409 not ready/busy, 401 unauthorized, 400 malformed.
- `GET /api/plans`: authenticated subscription list and state (no key material, no mask).
- `POST /api/plans/*`: authenticated plain-text key or `clear`; 202 means queued.

Host must equal the current STA/AP numeric IP with `:8080`; Origin, if supplied, must match. No CORS permission is granted. Authorization is rechecked under the same lock as final submission and disable. Error responses close sockets with rejected/unread bodies. PINs are display-only; status excludes network passwords, API keys and microphone data.

Use a trusted local network: HTTP is unencrypted and a network observer can steal a token. Pairing is not TLS. Do not expose port 8080 publicly. Bluetooth is not implemented.

## Validation

`python3 tests/run_remote_tests.py` needs Python 3, a C17 compiler, Node.js, and the cJSON source via `IDF_PATH` (or `CJSON_SRC` pointing at a directory containing `cJSON.c`). It tests the parser; extracted production HTTP handlers with Host/Origin, AP/STA, PIN lockout, bearer, queue failure, timeout, subscription body 408 and revocation stubs; and page JavaScript with DOM/fetch stubs for pairing, controls, status, errors, disconnect/recovery and stale responses. Voice/FIFO regressions and whitespace checks also pass.

**This round's code changes compiled on 2026-10-20 (`ninja -C build`, exit 0) but were not flashed; the on-device results above are historical. No hardware, real-phone layout/browser or hotspot connectivity tests were performed for this change.** Host stubs do not validate lwIP/RTOS scheduling. Hardware acceptance must cover Android/iOS hotspots, router/AP modes, IP changes, pairing races, disable during requests and combined voice/camera/Wi-Fi memory usage.

This PR is stacked on the offline voice PR. Merge voice first, then retarget the website PR to main. It adds no partition beyond the voice model partition and uses that feature's dependency/flashing requirements.

## Concurrent voice startup

Both feature workers are now allocated on demand and retire after cleanup; the idle task reclaims their stacks. A shared guard serializes voice/HTTP startup and temporarily holds an 8 KiB internal reserve. HTTP startup is admitted only with at least 32 KiB internal RAM free (24 KiB estimate + 8 KiB reserve) and an 8 KiB largest block; voice needs 72 KiB internal free plus at least 4.5 MiB PSRAM free and a 2 MiB largest PSRAM block (`resource_policy.h:9-15`). Admission failures display Low memory without disabling the other feature. Home shows internal/PSRAM free space separately.

No failure trace was available, so the reported return to the menu remains unconfirmed as reset versus navigation. Boot reset reason, startup heap/block/stack logs and key navigation logs support the next hardware investigation. The guard does not serialize other components or guarantee opaque library allocations. The current changes compiled but were not flashed; no real simultaneous-start test was performed.

## Subscription configuration

Use the paired dashboard's subscription section to save or clear OpenCode Go credentials. The request returns 202 (queued); polling distinguishes a pending NVS write, write failure and committed state from the separate HTTPS usage result. A key body that does not arrive within about two seconds answers 408: the page asks to retry and pairing stays valid. Keys are never returned or stored in browser storage; inputs clear on submit, provider change and sign-out. The old hotspot `/plan/key` returns 410. Future providers join the `plans` table and reuse this paired surface.

Phone play opens Audio on the device. Leaving Audio pauses playback and releases title resources while keeping resume position; Wi-Fi, phone control and enabled voice services remain online.
