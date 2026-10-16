# On-device Wi-Fi setup

Wi-Fi setup is performed entirely on the ESP32 screen. The Plans QR/web workflow is reserved for entering an API key.

## Join a network

1. Open **Home → Wi-Fi**, enable the radio, and wait for the automatic scan or tap **Scan**.
2. Select a network from the scrollable list. It shows SSID, WPA/Open and RSSI, sorted by signal strength, with the strongest record per SSID (up to 24 visible entries).
3. For secured networks, use the touch keyboard to enter an 8–63-byte password. Uppercase, lowercase, digits, symbols and backspace are available. Passwords are masked; the eye button toggles visibility. Tap **Connect** or keyboard confirmation. Open networks require no password but still require confirmation.
4. Successful connection displays SSID/IP and saves credentials for reconnect. Failed authentication does not replace the previous saved network. A storage failure is shown separately from successful connectivity; reconnect to retry saving.
5. **Cancel** returns to the list; closing Wi-Fi or leaving/rebuilding the page clears the input. **Forget** deletes saved credentials.

The ESP32-S3 supports 2.4 GHz. Use a phone hotspot's compatibility/2.4 GHz mode. This flow lists open and WPA/WPA2/WPA3 Personal networks; hidden SSIDs, WEP and enterprise authentication are not supported. UTF-8 SSIDs are retained, but the device font may not render every character.

K1/K2 move through results and K0 selects/submits. Password entry uses touch; long K0 retains the existing back action. Layout uses current screen dimensions; rotation rebuilds the page and discards unsubmitted passwords.

With no saved credentials, startup stays in STA mode and waits for on-device setup. It no longer automatically starts a provisioning hotspot, and respects a saved radio-off setting. Scan, connect and NVS work run outside LVGL. Explicit scanning can cancel ongoing reconnect attempts without erasing saved credentials. Queue/scan failures offer retry.

## Plans: scan a QR and enter an API key

Open **Plans → OpenCode Go → Set key**. The device explicitly starts the temporary key-transfer hotspot and displays its name, password, countdown and join QR. Scan to join; the phone may open the captive page automatically. Otherwise tap **Web QR** and scan `http://192.168.4.1/` after joining the hotspot, or enter that address manually. **Join QR** switches back. The page contains only the OpenCode Go API-key field/save action. **Close** stops the hotspot; existing session expiry remains active.

The key endpoint `/plan/key`, random session token, hotspot password and Host checks remain. The old Wi-Fi form is removed; `POST /connect` returns `410 Gone` and closes the socket. API keys are separate from Wi-Fi credentials and remote-control status.

## Phone remote control and validation

After connecting to a hotspot/router, use **Phone control** and `http://<device-IP>:8080`, as described in [mobile control](mobile-control.md). This is separate from the password keyboard and key portal. Phone hotspot isolation may prevent access.

Run `python3 tests/run_wifi_tests.py` for host tests of production queue, credential-copy/cleanup, validation, busy/error paths, scan state, reconnect cancellation and deferred persistence. Voice and remote regressions also apply. Per user request, no ESP compilation or flashing was performed. Touch input, QR recognition, orientation layout, real radio behavior and hotspot compatibility still require hardware validation.
