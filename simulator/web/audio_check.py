#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""量"模拟器到底有没有从电脑扬声器出声"：录一段**默认输出设备的环回**，逐块报峰值/有效值，
最后给结论。

为什么要单独量：PCM 交给 waveOut 之后，"有没有声音"在模拟器进程里就看不见了。sim.log 里的
[audio] 行只证明**有非静音样本送进了驱动、设备时钟在按实时推进**；真正离开声卡那一段只有录下来
才算数。所以这里录的是系统混音之后的信号——它是"扬声器上确实有声音"的证据，而不是"程序产生了
样本"的证据。对照着看更有说服力：暂停时录一段应该基本是静音，播放时再录一段应该明显有声。

依赖 sounddevice（自带 PortAudio）。它不在项目依赖里，装上就行：
    python -m pip install sounddevice
没装时不假装测过，直接说明原因并以 2 退出。

用法（模拟器与页面照常跑；播放/暂停用页面按钮或 sim_ctl.py click 驱动）：
    python web/loopback_selfcheck.py                      # 先自检环回端点是否接在输出上
    python web/audio_check.py --seconds 5                 # 播放中录 5 秒 → 应该有声音
    python web/audio_check.py --seconds 5 --control       # 暂停时录 5 秒 → 应该基本静音
    python web/audio_check.py --list                      # 列出可用的环回入口
    python web/audio_check.py --device 16 --wav cap.wav   # 指定入口，并存一份可以自己听

环回入口怎么挑：优先原生 WASAPI loopback（sounddevice 新版本 + 支持它的 PortAudio）；
否则在输入设备里找名字像环回的（立体声混音 / Stereo Mix / 主声音捕获 …），每个候选试录
0.6 秒，选电平最高的那个。这台机器上候选只有 WDM-KS 的"立体声混音"（设备 16）。
**先自检**：2026-10-06 再量时这个端点已经不响了（Python 自己放满幅 1 kHz 也录不到，
只有 -78 dBFS 底噪，而麦克风能听到同一个音），说明这台机器的环回端点没接在输出上，
不是模拟器的问题；此时改用 `BOX3_SIM_TAP`（模拟器给驱动程序样本的抽头）量样本，
或者用麦克风 + 纯音做 A/B。MME 的"主声音捕获驱动程序"是**默认输入设备（麦克风）**，
录到的是环境噪声，别拿它当环回。

坐标提示（320×240 横屏的音频页）：Prev/Play/Next 中心在 (86,145) (165,145) (243,145)，
音量滑杆在 y=186（x 从 22 到 302 对应 0~100%）。
"""
from __future__ import annotations

import argparse
import math
import sys
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parent
SIM_DIR = HERE.parent

# -50 dBFS 以下当作"基本没声音"：16 bit 下大约相当于峰值 ±100，比任何正常播放都低得多。
SILENT_DBFS = -50.0
# 名字里带这些字样的输入端点，通常是"把扬声器上正在放的东西录回来"。
# 注意别把 MME 的"主声音捕获驱动程序 / Primary Sound Capture Driver"算进来：那是**默认输入
# 设备**，在这台机器上就是麦克风阵列，录到的是环境噪声（实测暂停时也有 -35 dBFS），拿它当环回
# 会得出错误结论。真正的环回入口是"立体声混音 / Stereo Mix"这类。
LOOPBACK_HINTS = ("立体声混音", "stereo mix", "what u hear", "loopback", "wave out mix", "monitor of")


def dbfs(amplitude: float) -> float:
    if amplitude <= 0:
        return -math.inf
    return 20.0 * math.log10(amplitude)


def list_loopback_candidates(sd) -> list[tuple[int, str]]:
    found = []
    for dev in sd.query_devices():
        if dev["max_input_channels"] < 1:
            continue
        name = dev["name"]
        if any(hint in name.lower() for hint in LOOPBACK_HINTS) or "立体声混音" in name:
            found.append((dev["index"], name))
    return found


def open_stream(sd, np, args):
    """(info, note)。先试原生 WASAPI loopback，再在候选环回输入端点里**试录**挑一个。

    只按"能不能打开"挑是不够的：这台机器上 WDM-KS 的"立体声混音"能打开，录到的却一直是静音
    （用它的电平会得出"没声音"的错误结论）。所以每个能打开的候选先录 0.6 秒，选电平最高的那个，
    并把各候选的电平都打印出来，选错了还能用 --device 指定。
    """
    if args.device is not None:
        target = args.device
        info = sd.query_devices(int(target) if str(target).isdigit() else target)
        return info, "指定的设备"

    try:
        extra = sd.WasapiSettings(loopback=True)
    except Exception:  # noqa: BLE001 - 老版本 sounddevice 没有这个参数
        extra = None
    if extra is not None:
        out = sd.query_devices(kind="output")
        return out, "原生 WASAPI loopback"

    candidates = list_loopback_candidates(sd)
    if not candidates:
        return None, "没有找到环回入口（可用 --device 指定，或看 --list）"

    best = None
    print("候选环回入口的试录电平：")
    for index, name in candidates:
        info = sd.query_devices(index)
        rate = int(info["default_samplerate"])
        channels = max(1, min(2, int(info["max_input_channels"])))
        try:
            chunk = sd.rec(int(0.6 * rate), samplerate=rate, channels=channels, device=index,
                           dtype="float32", blocking=True)
        except Exception as exc:  # noqa: BLE001 - 这个端点打不开就换下一个
            print(f"  {index:>3} {name}: 打不开（{exc}）")
            continue
        peak = float(np.max(np.abs(chunk))) if chunk.size else 0.0
        print(f"  {index:>3} {name}: 峰值 {peak:.4f}（{dbfs(peak):.1f} dBFS）")
        if best is None or peak > best[0]:
            best = (peak, info)
    if best is None:
        return None, f"候选端点都打不开（{', '.join(str(i) for i, _ in candidates)}）"
    return best[1], "候选里电平最高的环回入口"


def main() -> int:
    parser = argparse.ArgumentParser(description="默认输出设备的环回录音检查（模拟器有没有真的出声）")
    parser.add_argument("--seconds", type=float, default=5.0, help="录多久，默认 5 秒")
    parser.add_argument("--device", default=None, help="环回入口（名字或序号），默认自动挑")
    parser.add_argument("--wav", default=None, help="把录到的内容另存为 WAV（16 bit），便于自己听")
    parser.add_argument("--control", action="store_true",
                        help="对照用：期望静音（对着暂停/停止的状态录），有声则算失败")
    parser.add_argument("--list", action="store_true", help="只列出候选环回入口")
    args = parser.parse_args()

    try:
        import numpy as np
        import sounddevice as sd
    except Exception as exc:  # noqa: BLE001 - 只想给出可操作的提示
        print(f"需要 sounddevice 才能录环回：{exc}", file=sys.stderr)
        print("装法：python -m pip install sounddevice", file=sys.stderr)
        return 2

    if args.list:
        print("候选环回入口：")
        for index, name in list_loopback_candidates(sd):
            print(f"  {index:>3}  {name}")
        print(f"默认输出：{sd.query_devices(kind='output')['name']}")
        return 0

    info, note = open_stream(sd, np, args)
    if info is None:
        print(f"录不了环回：{note}", file=sys.stderr)
        return 2
    index = info["index"]
    rate = int(info["default_samplerate"])
    channels = max(1, min(2, int(info["max_input_channels"])))
    print(f"环回入口：{info['name']}（{note}）")
    print(f"录音参数：{rate} Hz, {channels} ch, {args.seconds:g} 秒")

    per_block: list[tuple[float, float]] = []
    peak_all = 0.0
    recorded_all = None
    try:
        # sd.rec 走 PortAudio 的回调路径；这台机器上 MME 端点的阻塞读（InputStream.read）会一直
        # 返回全零，所以这里用 sd.rec 一次录完，再切块统计。
        data = sd.rec(int(args.seconds * rate), samplerate=rate, channels=channels, device=index,
                      dtype="float32", blocking=True)
        recorded_all = data
    except Exception as exc:  # noqa: BLE001
        print(f"录音失败：{exc}", file=sys.stderr)
        print("常见原因：输出设备被独占、采样率不被支持、端点被禁用。", file=sys.stderr)
        return 2

    block_frames = max(1, int(rate * 0.25))
    for start in range(0, data.shape[0], block_frames):
        chunk = data[start:start + block_frames]
        if chunk.size == 0:
            continue
        peak = float(np.max(np.abs(chunk)))
        rms = float(np.sqrt(np.mean(np.square(chunk.astype(np.float64)))))
        peak_all = max(peak_all, peak)
        per_block.append((peak, rms))

    print(f"\n{'块':>4} {'峰值':>9} {'峰值 dBFS':>10} {'RMS dBFS':>10}")
    for i, (peak, rms) in enumerate(per_block, 1):
        print(f"{i:>4} {peak:>9.4f} {dbfs(peak):>10.1f} {dbfs(rms):>10.1f}")

    loud = sum(1 for peak, _ in per_block if dbfs(peak) > SILENT_DBFS)
    total_s = len(per_block) * 0.25
    print(f"\n整体峰值 {peak_all:.4f}（{dbfs(peak_all):.1f} dBFS），{loud}/{len(per_block)} 块有声，"
          f"共约 {total_s:.2f} 秒")

    if args.wav and recorded_all is not None:
        out = Path(args.wav)
        if not out.is_absolute():
            out = Path.cwd() / out
        out.parent.mkdir(parents=True, exist_ok=True)
        pcm = np.clip(recorded_all, -1.0, 1.0)
        with wave.open(str(out), "wb") as wav:
            wav.setnchannels(channels)
            wav.setsampwidth(2)
            wav.setframerate(rate)
            wav.writeframes((pcm * 32767.0).astype(np.int16).tobytes())
        print(f"已存 {out}（{out.stat().st_size / 1024:.0f} KB）")

    if args.control:
        if dbfs(peak_all) > SILENT_DBFS:
            print("结论：对照录到了声音——此时模拟器应该没有在放，检查是不是别的程序在出声。")
            return 1
        print("结论：对照是静音，符合预期。")
        return 0
    if dbfs(peak_all) > SILENT_DBFS:
        print("结论：默认输出设备上确实有声音。")
        return 0
    print("结论：几乎没录到声音——检查系统音量/静音，或模拟器那边是否真的在放（看 sim.log 的 [audio] 行）。")
    return 1


if __name__ == "__main__":
    sys.exit(main())
