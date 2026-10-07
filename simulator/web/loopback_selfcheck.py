#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""环回端点自检：这台机器的"立体声混音"到底有没有接在输出上。

绕开模拟器，直接用 PortAudio 放一个满幅 1 kHz 音，同时录（a）候选环回端点、（b）麦克风。
判定很简单：满幅纯音若在环回里也录不到，那么这个端点就没有接在输出上——此时
`audio_check.py --control` 之类的结论都不可信，应该改用
`BOX3_SIM_TAP`（模拟器送给驱动的样本抽头）量样本，或麦克风 + 纯音做 A/B。

为什么需要它：2026-10-05 这台机器的 WDM-KS"立体声混音"还能录到模拟器的 1 kHz 纯音
（带内 83.4%），2026-10-06 就只剩自己的底噪了（-78 dBFS，连 Python 放的满幅音都录不到），
而同一次测量里麦克风能听到那个音（1 kHz 带内 -3.1 dB）。端点会不会接在输出上是**系统侧**的
事（声卡驱动/录音源选择），模拟器不碰也改不了，所以这里只做判定。

依赖 sounddevice：python -m pip install sounddevice
用法：
    python web/loopback_selfcheck.py            # 默认 6 秒
    python web/loopback_selfcheck.py --seconds 4
"""
from __future__ import annotations

import argparse
import sys
import time

TONE_HZ = 1000.0
TONE_AMP = 0.9
LOOPBACK_HINTS = ("立体声混音", "stereo mix", "what u hear", "loopback", "wave out mix", "monitor of")


def band_db(mono, rate: float, low: float, high: float) -> float:
    """某个频段内的能量（dB，任意参考）：用 FFT 幅度谱的均方根。"""
    import numpy as np

    spec = np.abs(np.fft.rfft(mono * np.hanning(len(mono))))
    freqs = np.fft.rfftfreq(len(mono), 1.0 / rate)
    sel = (freqs >= low) & (freqs < high)
    return 20.0 * float(np.log10(float(np.sqrt(np.mean(spec[sel] ** 2))) + 1e-12))


def main() -> int:
    ap = argparse.ArgumentParser(description="环回端点自检（放满幅纯音，看哪些端点能录到）")
    ap.add_argument("--seconds", type=float, default=6.0)
    ap.add_argument("--tone", type=float, default=TONE_HZ)
    args = ap.parse_args()

    try:
        import numpy as np
        import sounddevice as sd
    except Exception as exc:  # noqa: BLE001
        print(f"需要 sounddevice 才能自检：{exc}", file=sys.stderr)
        print("装法：python -m pip install sounddevice", file=sys.stderr)
        return 2

    targets = []
    for dev in sd.query_devices():
        if dev["max_input_channels"] < 1:
            continue
        if any(hint in dev["name"].lower() for hint in LOOPBACK_HINTS):
            targets.append((dev["index"], dev["name"], "候选环回"))
        elif "麦克风" in dev["name"] or "microphone" in dev["name"].lower():
            targets.append((dev["index"], dev["name"], "麦克风（对照）"))
    if not targets:
        print("没有找到环回候选或麦克风", file=sys.stderr)
        return 2

    out = sd.query_devices(kind="output")
    print(f"默认输出：{out['name']}；测试音 {args.tone:.0f} Hz，满幅 {TONE_AMP}")
    rate = 44100
    t = np.arange(int(args.seconds * rate)) / rate
    tone = (TONE_AMP * np.sin(2 * np.pi * args.tone * t)).astype(np.float32)
    stereo = np.column_stack([tone, tone])

    results = []
    for index, name, kind in targets:
        info = sd.query_devices(index)
        in_rate = int(info["default_samplerate"])
        ch = max(1, min(2, int(info["max_input_channels"])))
        sd.play(stereo, samplerate=rate, blocking=False)
        time.sleep(0.3)
        try:
            rec = sd.rec(int(args.seconds * in_rate), samplerate=in_rate, channels=ch, device=index,
                         dtype="float32", blocking=True)
        except Exception as exc:  # noqa: BLE001
            sd.stop()
            print(f"  {index:>3} {name[:40]:<42} {kind}：打不开（{exc}）")
            continue
        sd.stop()
        mono = rec[:, 0].astype(np.float64)
        peak = float(np.max(np.abs(mono))) if mono.size else 0.0
        in_band = band_db(mono, in_rate, args.tone * 0.9, args.tone * 1.1)
        wide = band_db(mono, in_rate, args.tone, args.tone * 4)
        print(f"  {index:>3} {name[:40]:<42} {kind}：峰值 {peak:.5f}（{20 * np.log10(peak + 1e-12):6.1f} dBFS），"
              f"纯音带内 {in_band:7.1f}，1-4 kHz {wide:7.1f}")
        results.append((kind, in_band))
        time.sleep(0.4)

    loops = [v for k, v in results if k == "候选环回"]
    mics = [v for k, v in results if k.startswith("麦克风")]
    if not loops:
        print("结论：没找到候选环回端点，只能用麦克风对照。")
        return 2
    if mics and max(loops) < max(mics) - 10:
        print(f"结论：环回端点没有接在输出上（纯音带内 {max(loops):.1f}，麦克风 {max(mics):.1f}）。"
              "别用环回下结论：改用 BOX3_SIM_TAP 量样本，或麦克风 + 纯音 A/B。")
        return 1
    print(f"结论：环回端点能录到输出（纯音带内 {max(loops):.1f}）——可以按 web/README.md 用 audio_check.py。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
