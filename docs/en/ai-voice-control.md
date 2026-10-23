# AI music voice control

[中文](../AI语音控制.md)

The first version runs board microphone → configurable speech-to-text (ASR) → Chat Completions → a fixed local music action. The existing offline recognizer remains available and must be stopped before AI recording. Nothing records or calls the cloud at boot.

Pair a phone, expand **AI 语音控制音乐**, and configure the AI endpoint, model and key. The requested OpenCode Go preset is `https://opencode.ai/inference/go/openai/v1/chat/completions`, model `glm-5.3-flash`. Configure a separate ASR HTTPS endpoint, model and key for board-microphone input. The ASR endpoint must accept OpenAI-compatible multipart Audio Transcriptions (`model`, `response_format=json`, and a 16 kHz mono PCM16 WAV file) and return a JSON `text` string. The endpoint starts blank; `whisper-1` is editable and not universally supported.

Press the phone's recording button or **Setting → AI music: talk / cancel** on the device, then speak for up to eight seconds. The phone can stop and submit early. The device button cancels an active turn. Text input, including phone keyboard dictation, bypasses board recording and ASR. Supported actions: play, pause, next, previous, volume 0–100; one action per turn. Named-song selection, online music search, arbitrary device actions and continuous/wake-word conversations are outside this version.

The phone shows transcription and execution results, with optional browser speech synthesis. **ESP speaker synthesis/playback of AI replies is not implemented.** The device displays stage text; details appear on the phone.

## Provider and data boundaries

The [official Go documentation](https://opencode.ai/v2/docs/console/go/), checked on 2026-10-22, lists the preset but says Go is primarily for coding-agent traffic. Acceptance of device-control conversations has not been verified. The client identifies itself as `box3-ai-music/1.0`, sends a session ID, and does not impersonate a coding agent or bypass restrictions. Select a general-purpose compatible API if the service does not support this use. Go documentation does not establish an ASR entitlement; a Go key alone does not supply board speech recognition.

AI and ASR keys are separate from subscription-monitor keys, stored in NVS `box3_ai/config_v1`. They are never returned to the phone or logged; changing an endpoint does not reuse its old key. Blank keys retain saved keys only for unchanged endpoints. Clear removes this configuration and conversation context. NVS encryption is not newly enabled, and the existing phone configuration connection is local HTTP: use a trusted network.

Recordings stay in RAM, are sent to the selected ASR, and are wiped/freed. Text plus one previous successful turn goes to the AI provider. Cancellation clears context. HTTPS validates certificates and refuses redirects, HTTP, URL credentials and query parameters. No automatic retry or paid-provider fallback is performed.

Strict JSON validation accepts only `none/play/pause/next/previous/volume`, rejects unknown/duplicate fields, invalid or truncated completions and tool calls, and bounds volume. Play actions enter the existing media queue; accepted does not mean playback completed. Cancellation prevents late results from submitting new actions; already queued actions cannot be withdrawn. Page exit/background attempts cancellation, but delivery is not guaranteed when offline. Physical cancellation remains available.

Responses are capped at 8 KiB. Each service call has a 10-second I/O timeout and checks a 30-second budget between operations. Input shorter than 0.5 seconds or near-silence is rejected. This is not full VAD/AEC: music playback and noise may impair recognition. An ADC shutdown failure retains microphone ownership; restart and check hardware before reuse.

## Validation

Run `tests/run_ai_tests.py` and `tests/run_remote_tests.py` with `CJSON_SRC`, plus `tests/run_voice_tests.py` and `idf.py build`. Tests exercise production parsers, worker and HTTP handlers with mocked SDK/network services, including cancellation, buffered HTTP bodies, size/truncation errors, failed configuration writes, microphone exclusivity, silence, secret isolation and web behavior.

No real provider key was used. Firmware has not been flashed; real microphone/ASR/Go behavior, memory under concurrent camera/playback, and browser speech synthesis still require hardware/provider acceptance.
