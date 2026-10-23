# Offline voice control

An optional [AI music voice module](ai-voice-control.md) adds user-configured AI/ASR and on-demand natural-language input. This page describes the existing offline recognizer; the two paths exclusively own the microphone.

[中文](../语音控制.md)

Enable **Voice control** on Home and wait for **Listening**. Say the Mandarin commands 播放 (play), 暂停 (pause), 下一首 (next) or 上一首 (previous), without a wake word. The switch defaults off after every boot and is not persisted. Listening continues outside Home until disabled. Recognition runs locally; raw audio is neither uploaded nor saved to the SD card.

Voice control always initialises at boot — it is not module-gated and costs only a mutex until enabled — and is switched on from Home. That row needs a media module: with Gallery, Video, Audio and Camera all disabled it shows `Needs a media module` and the switch is disabled and unchecked, because command playback needs the media task. Module changes take effect after **Modules → Restart now**; disabling Setting also hides the Home page where the switch lives.

Play/pause are explicit, idempotent FIFO commands: repeating pause never resumes playback. Next/previous preserve the physical-key behavior (continue playing if playing, otherwise select a track). Commands are executed by the media task; an accepted request means queued, not completed. Keys, voice and phone share playback state. Explicit voice/phone play requests the Audio page; leaving pauses playback and releases title resources while preserving resume position. Missing SD/audio readiness and a full queue do not accumulate commands for later card insertion.

## Implementation

The ATK_DNESP32S3B3 V1.0 schematic connects MK1 to ES7210 MIC1 (I²C 0x40), DIN to GPIO41, DAC DOUT to GPIO40, and shared MCLK/BCLK/LRCK to GPIO21/38/39. I2S0 allocates full-duplex channels at the existing 44.1 kHz playback rate. RX remains disabled until requested. MIC1's left slot passes through a 63-tap 6.5 kHz low-pass filter and rational 441:160 resampling to 16 kHz mono for MultiNet6 Chinese.

Dependencies are pinned to `espressif/esp-sr` 2.0.1 and `espressif/esp_codec_dev` 1.6.2. The ES7210 uses the maintained codec driver; partial-init cleanup follows its Apache-2.0 `es7210_stop()` standby sequence. See dependencies for model/library licenses. ADC access shares the board I²C lock and never power-cycles the DAC rail.

A dedicated worker loads models, captures and recognizes. UI callbacks only change requested state. A generation counter invalidates results from an earlier listening session. Confidence must be at least 0.60 (the current source setting), with a 1.2-second interval after a successfully queued command. Off immediately blocks new submissions; queued media commands finish. `Stopping...` remains visible until teardown; shutdown failures report an error. Off releases models/buffers and disables RX/ADC, while shared TX clocks remain available to playback.

RX DMA adds about 16 KiB of data plus descriptors; the voice task uses an 8 KiB stack. Enabled recognition also uses model PSRAM and input/frame buffers. Actual peak memory and coexistence with Wi-Fi/camera require hardware measurements.

## Models and flashing

The original NVS/PHY/factory locations are retained. A 6 MiB `model` partition starts at `0x410000` and ends at `0xA10000`, within 16 MiB flash. Defaults select `CONFIG_SR_MN_CN_MULTINET6_QUANT=y`; no wake model is selected. The model directory validator requires `mn6_cn` and checks bounds, counts and terminated names before calling ESP-SR. This is not weight authentication.

The next normal ESP-IDF 5.5.5 build resolves the pinned additions and updates `dependencies.lock`; no hashes were fabricated. Flash the updated partition table, application and generated `build/srmodels/srmodels.bin` (normally through `idf.py flash`). An application-only flash is insufficient. NVS need not be erased.

## Verification and limits

`python3 tests/run_voice_tests.py` runs host C17 tests: resampling ratio, silence/DC, >40 dB suppression at 12 kHz, confidence/command/cooldown boundaries, malformed model directories, the existing nine FIFO contracts, explicit command retention, and extracted production lifecycle/media-handler functions (disable/re-enable, stale results, failure/retry, full queue, idempotence and track navigation).

**This round's code changes compiled on 2026-10-20 (`ninja -C build`, exit 0) but were not flashed; the on-device results above are historical. Microphone/recognition quality was not tested on hardware.** Host stubs do not validate hardware or RTOS scheduling. Check repeated enable/disable, play from pause, all four commands, missing card/model, UI rotation/page changes, Wi-Fi/camera coexistence, actual sample rate/channel, long-running memory and ADC standby.

This first version targets near-field commands without AEC or a wake word. Loud playback, noise and similar speech in music can cause misses or false commands. Confidence/cooldown are not speaker authentication. A future AEC path needs a time-aligned speaker reference.

## Concurrent startup and diagnostics

The voice worker is now created on demand and exits after stop/error so the RTOS idle task can reclaim its 8 KiB stack. Model/buffers remain session-owned; the 2 KiB input copy now uses PSRAM while I2S DMA stays internal. A shared resource guard serializes voice/HTTP startup, checks internal/PSRAM free space and largest blocks, and holds a temporary 8 KiB internal reserve until startup finishes or fails. Conservative thresholds are defined in `resource_policy.h`; they are admission estimates, not guarantees about opaque ESP-SR allocations or other components. Home reports low memory instead of claiming successful startup.

COM11 traces on 2026-10-16 confirmed that Wi-Fi scan completion overflowed the sys_evt stack and rebooted the board. The scan workspace now uses PSRAM. The former 32 KiB contiguous reserve also rejected HTTP with about 84 KiB free and a 31,744-byte largest block. Boot logs now identify reset reason; stage logs include internal/PSRAM free/largest blocks and the current task's minimum free stack. Capture startup through failure to distinguish reset from UI navigation. The current changes compiled but were not flashed, and no hardware validation of the module gating was performed.
