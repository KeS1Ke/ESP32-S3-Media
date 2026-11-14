# Mobile Wi-Fi control

[中文](../手机控制.md)

The ESP32 serves a responsive phone dashboard locally, with no app installation, cloud or CDN. It controls play/pause, previous/next, volume, offline voice recognition and the camera shutter, and polls actual device status. Explicit play opens Audio; leaving pauses playback and releases title resources.

## Phone-hotspot setup

Keep the ESP32 connected to your phone's hotspot. Enable **Setting → Phone control** on the device and open the exact address shown, including `http://` and `:8080`, in that phone's browser. The IP is dynamic; do not copy a fixed example subnet.

A hotspot host can usually reach its clients, but some Android/iOS implementations or isolation settings block this. Successful Internet access by the ESP32 does not prove local browser reachability. Check the displayed IP, HTTP/port, hotspot state and VPN/proxy settings. If blocked, join both devices to a router that permits local clients. Wi-Fi credentials are entered on the device screen (Setting → Wi-Fi → Scan → select → keyboard). Subscription keys are configured in the paired dashboard; the legacy hotspot no longer accepts keys.

Phone control is not module-gated: its worker starts at every boot, but it needs the network, and the Wi-Fi stack starts only when Setting or Plans is enabled. If boot skipped Wi-Fi (`Wi-Fi skipped: Setting and Plans are disabled`), enable Setting or Plans on the Modules page and tap **Restart now**; until then the dashboard is unreachable even though the server task exists.

## Pairing and controls

Choose either pairing method: scan **Scan QR** with the phone camera and open the link for automatic pairing, or open the address manually and enter the six-digit **Code**. The QR carries `#pair=six-digits` in the URL fragment, which is not sent in the page GET request. The page removes it with `history.replaceState` before submitting the existing pairing POST, and does not store the code. The device hides the QR after successful pairing. Each enabled session pairs once with one browser; successful pairing hides the code. Tokens live in `sessionStorage` (or memory if unavailable). Restarting the device or toggling Phone control off/on invalidates old tokens and creates a new code. The page's sign-out clears its local token; re-pair by toggling the device switch.

Status refreshes every 1.5 seconds and pauses in a hidden tab. Commands show acceptance before actual status is read. Disconnection disables controls; recovery fetches a fresh snapshot. Timed-out commands are not automatically replayed because they may already have executed. Check state after reconnecting.

Start live preview on the phone to open the camera remotely, or open Camera on the device. Preview needs no SD card; saving a photo requires one. Photos stay in `/sdcard/DCIM`; the website does not download photos; Gallery deletion is available in the device control panel. Voice states reflect the actual worker. Switching off remote control prevents new submissions but does not cancel queued actions, pause music or disable voice.

## Transport and access

`components/remote_control` embeds the buildless page and serves it on port 8080 (HTTP control port 32769), separate from key-portal ports 80/32768. Lifecycle runs outside LVGL. It allows three client sockets, one-second send/receive timeouts and a bounded body reader.

- `GET /`: static page, valid local numeric Host required.
- `POST /api/pair`: plain-text six-digit code; returns a 128-bit hex bearer token. Five wrong codes lock attempts for 60 seconds. One pairing per enabled session.
- `GET /api/status`: authenticated numeric/boolean playback, SD, voice and capture snapshots.
- `POST /api/command`: authenticated plain-text allowlist: `play`, `pause`, `next`, `previous`, `volume=0..100`, `voice_on`, `voice_off`, `capture`, `camera_on`, `camera_off`. 202 means accepted, 409 not ready/busy, 401 unauthorized, 400 malformed.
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

## Additional media formats (2026-10-22)

The phone upload card preserves pairing, 32 KiB chunks, the 128 MiB output limit and no-overwrite behavior. Uploads queue a catalog refresh; they do not start playback or provide live screen mirroring.

- MP3, PCM16 WAV, FLAC and MJPEG AVI upload directly. AVI audio must be PCM16 or MP3; the extension alone does not establish compatibility.
- M4A, AAC, OGG, Opus, WebA and AIFF/AIF are decoded locally by the phone browser, then uploaded as 22.05 kHz mono PCM16 WAV. Codec availability depends on the browser. Unsupported, damaged or DRM-protected files fail before upload starts.
- Phone conversion accepts at most 16 MiB of compressed input, five minutes of decoded audio and two channels. Output names use the first 20 Unicode characters of the original stem plus `-box3.wav`. Conversion mixes stereo, resamples and discards tags. Decoding requires the complete file in memory; duration is checked after decoding, so peak memory is not guaranteed to fit every phone. Keep the page in the foreground and use desktop conversion for long recordings.
- MP4, MOV, MKV and WebM video require desktop FFmpeg conversion. Supported source codecs depend on the installed FFmpeg build. The firmware does not gain H.264/H.265 decoding, and the phone page does not transcode video.

Install Python 3 and FFmpeg on your computer, then run from the repository root:

```sh
python3 tools/prepare_media.py input.mp4 clip.avi
python3 tools/prepare_media.py input.mkv clip-short.avi --seconds 60
python3 tools/prepare_media.py recording.m4a recording.wav
```

Video output is 320×240 MJPEG at 15 fps with proportional scaling and padding, plus optional 22.05 kHz mono PCM16 audio. Silent videos are supported. WAV output selects the first audio stream. Existing outputs are never replaced, conversion failures clean temporary files, and outputs over 128 MiB are rejected; shorten them with `--seconds`. Copy the result to the phone and upload it in the paired page, or copy it directly to the SD card's `VIDEO` / `MUSIC` directory.

Validation: host remote protocol, HTTP authentication and web behavior tests passed, including WAV headers/PCM samples, converted uploads, decoding failures and size/duration guards. Real FFmpeg tests covered AAC to WAV, portrait MP4 to AVI with/without audio, malformed input and no-overwrite behavior. The ESP-IDF 5.5.5 firmware build passed; flashing, real phone browser decoding and BOX3 playback acceptance remain unperformed. Video settings are conservative defaults; frame rate and A/V synchronization still require hardware validation.


## Wi-Fi camera monitoring (2026-10-22)

Connect the phone and BOX3 to the same LAN or a hotspot permitting local access. Enable **Setting → Phone control**, open the displayed address including `:8080`, and pair using the six-digit code. **Start live preview** in the phone camera card now opens the GC0308 through the media task without requiring the device Camera page. Starting monitoring halts the current Gallery/Video view so the media task can service the camera. Preview needs no SD card; the capture button saves a still photo to SD when ready. This does not record video.

`camera_on` / `camera_off` use the authenticated command endpoint. HTTP 202 acknowledges an asynchronous request. `GET /api/camera/frame` enforces Host/Origin and Bearer authentication and returns uncached 320×240 little-endian RGB565 (153600 bytes). It returns 410 for an inactive/expired lease, 409 while no frame is ready, and 401 for unauthorized requests. The page restarts the lease after 410 and discards frames arriving after stop or logout.

Remote preview owns a renewable 15-second lease. Authenticated frame requests refresh it. Disconnects or lost stop requests release remote ownership when the media task next polls after expiry; long-running media work can delay cleanup. An open local Camera page retains ownership when phone preview stops. Disabling Phone control immediately revokes the remote lease, with hardware cleanup on the media task. The media service must be running; disabling all media modules prevents remote startup.

The phone tries one frame every 350 ms with at most one frame request in flight and a four-second timeout. Errors hide the old image and display retry status. Uploads pause frame requests. Closing preview, signing out, or hiding the browser tab sends `camera_off`; foregrounding requires manually restarting preview. Each displayed frame includes the phone's receive time. Theoretical polling capacity is about 2.9 fps / 0.44 MB per second of raw pixels; actual performance depends on Wi-Fi, transfer time and device load.

Validation: `tests/run_camera_remote_tests.py` checks production lifecycle and frame-handler code for startup, SD-independent preview, lease renewal/expiry, stop, local ownership, capture, authentication, buffer release and revocation before sending. Remote protocol/HTTP/web tests and lifecycle regression passed, including expired-lease restart, stale-frame rejection and background stop. The ESP-IDF 5.5.5 build passed; flashing and real phone/camera acceptance remain unperformed.


## QR pairing validation (2026-10-22)

QR and manual entry share the existing one-pair-per-session verification, rate limiting and token issuance. The QR is a pairing credential for the current session. Toggling Phone control generates a new code; old links are checked against the current session. Scanning does not join Wi-Fi automatically: both devices must already have local connectivity. Use the system camera or manual entry if a scanning app cannot open the link.

`tests/run_qr_pairing_tests.py` checks the production URL builder for readiness, hiding after pairing, code changes and buffer boundaries. Remote tests cover automatic pairing POST, fragment removal, malformed/expired links, manual fallback and existing authentication/rate limiting. These host tests passed; the ESP-IDF 5.5.5 build also passed. Actual displayed-code scanning and Android/iOS hardware acceptance remain unperformed.

## Full phone control panel

After pairing, expand the device control panel. It provides controls and actual state for existing firmware features; it is not an LCD screen mirror. Live imagery remains the camera preview.

| Area | Phone controls |
| --- | --- |
| Navigation | Menu, Setting, Gallery, Video, Audio, Camera, Wi-Fi, Plans, usage, Modules and Back |
| Gallery | Previous/next, zoom/fit, confirmed deletion of the selected image |
| Video | Previous/next, explicit play/resume and pause; shared volume slider |
| Audio/voice | Existing transport, volume and offline voice switch |
| Camera | Live monitoring, capture, mirror/flip/90° rotation; device-page fit/fill and photo review |
| Display | Auto rotation and warm/cool accent; failed saves do not update settings |
| Network | Scan results, manual SSID/password connection and persistence, enable/disable and forget |
| Modules | All six module switches, save and restart; saved and boot-active masks are separate |
| Plans | Key configuration, rolling/weekly/monthly usage, explicit refresh |
| Session | Sign out and disable Phone control |

Gallery/Video commands require the matching device page. Camera fit/review requires Camera on the LCD. Navigation rejects modules disabled at boot; changed masks apply after restart. Disabling Setting hides the local Phone control switch; disabling both Setting and Plans skips Wi-Fi next boot. The phone confirms deletion, module saving, network changes/disconnection, restart and remote shutdown. Once disconnected, use the device to restore networking or reopen its new address.

Mirror/flip/rotation updates are applied to phone preview when device state refreshes and do not alter saved photos. Camera review affects the LCD only. Gallery/Video media plays on the device; the phone shows names, positions and state, without gallery thumbnails or video retransmission.

`GET /api/device` and `POST /api/device` preserve Host/Origin and Bearer checks. POST accepts JSON such as `{"action":"video_pause","value":0}`; disruptive operations require `"confirm":true`. Gallery deletion includes the latest snapshot's `delete_target`; the media code compares the complete current path under the catalog lock before queueing deletion. Wi-Fi passwords are not returned or stored in browser storage; inputs clear after submission/logout.

HTTP submits to a single command slot, returning 409 while busy. The LVGL owner consumes it and calls existing UI/media/network APIs. HTTP 202 returns a sequence; snapshots publish busy/result fields. Dispatch success does not establish completion of SD deletion, Wi-Fi connection or usage fetching: observe their actual state. Disabling/re-enabling Phone control cancels commands not yet taken; operations already taken may finish. Late responses after logout are ignored, and polling preserves unsaved module selections.

New host checks: `tests/run_device_tests.py` covers parsing, mailbox ownership, module/page guards, failed settings saves and HTTP JSON/confirmation/auth/revocation. `tests/run_phone_media_tests.py` exercises production exact-target deletion and explicit video state. Web tests cover state rendering, cancelled confirmation, password clearing, errors and unsaved edits. The Windows-only `tests/run_media_command_tests.py` cannot run in this Linux environment.


### Combined validation

ESP-IDF 5.5.5 full and final incremental `idf.py --no-ccache build` passed. `box3_template.bin` is 0x2ce6a0 bytes, leaving 30% of the 4 MiB application partition free. Host remote protocol/HTTP/web, QR, camera, device-command, media-control, navigation, lifecycle, module and video-key checks passed, as did real FFmpeg conversion tests. No flashing, physical BOX3 or real phone browser tests were performed; the Windows media integration harness was not run on Linux.

## Screen privacy

The paired phone can opt into screen blackout using the privacy switch. This turns off the LCD backlight only, preserving camera/audio power and remote control. It is not saved in settings. A dedicated heartbeat renews a 15-second lease every 3 seconds. Logout, page exit and backgrounding attempt immediate release; lost notifications or Wi-Fi loss fall back to device-side expiry. Reconnection does not automatically black out the screen again. Disabling Phone control, rotating the session or rebooting restores the backlight.

Authenticated `POST /api/privacy` accepts `on`, `off`, or `heartbeat`; the response reports the applied `privacy` state. Expired heartbeats cannot reacquire a lease. I2C failures return 503 and restoration is retried. Hardware acceptance remains required: toggle while playing/streaming, logout, background, close the browser, disconnect Wi-Fi, and reconnect after expiry.

## AI music voice control

The paired console now configures separate AI/ASR credentials, starts/stops/cancels board recording, accepts text, shows transcription/results and optionally reads replies on the phone. See [setup and validation limits](ai-voice-control.md). The OpenCode Go preset is a text provider; board voice input needs separate ASR.

## DSH completion reminders

[reminder-dsh](https://github.com/KeS1Ke/reminder-dsh) can use the current Phone control pairing session. Connect the device and backend computer to the same LAN, or join a computer hotspot. Enter the board address and six-digit code in DSH Notifications, pair, then send a test. The existing single-client pairing and credential lifetime apply: either the computer or phone uses that session, and board restart or Phone control reset requires pairing again.

Authenticated `POST /api/reminder` uses the existing Host/Origin/Bearer guards and accepts a JSON body smaller than 1024 bytes:

```json
{"version":1,"type":"task.completed","id":"unique-completion-id","title":"Task finished","message":"Tests passed.","sound":true}
```

`id` is 1–64 ASCII letters/digits/`-`/`_`; title is 1–128 UTF-8 bytes, message 0–384, with no control characters; sound is a boolean. A queued item returns 202 with `accepted:true, duplicate:false`. Retries of one of sixteen recent ids return 202 with `duplicate:true`, even after display. A full four-slot queue returns 409 without consuming the id. Body timeout is 408, malformed input 400 and expired pairing 401.

The LVGL task displays each item on its top layer for 10 seconds or until **Dismiss / Next**, preserving it across page rebuilds and rotation. Turning Phone control off clears pending items and dismisses the popup. A 0.6-second two-note chime mixes through the existing I2S writer, preserving paused music and requiring no SD sound file. It needs initialized media hardware and uses the media volume. A missing speaker still permits text plus `Speaker unavailable`. Screen privacy remains effective.

Run `tests/run_reminder_tests.py` for production protocol/queue/HTTP/tone/output-loop host tests. RTOS scheduling, touch layout, Wi-Fi latency and speaker volume still require hardware acceptance. Delivery while the computer sleeps or board is offline is not guaranteed; the plugin uses bounded retries.
