#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""量模拟器的发布节奏是不是锁在屏幕原生帧率上（默认 60 fps；依据见 PROTOCOL.md §1）。

以 frame.bin 头部 32 字节里的 seq 作为"发布了新帧"的信号（不用文件修改时间：Windows 的
文件时间戳精度可能只有十几毫秒，而 60 fps 只有 16.7 ms），记下每次变化的时刻再算帧率与间隔。

三种量法，验证的东西不同，别混着看：

  --probe   模拟器要以 --fps-probe 启动。该模式忽略"画面有没有变"，每个锁帧格子都发布，
            所以**这里量到的就是锁帧本身**：帧率、16.67 ms 网格、有没有超速。
  --ui      普通模式，用真实 UI 负载（点菜单图标翻到图库、key esc 回菜单）量**内容帧率**。
            这个 UI 只在翻页/换图时重绘，内容本身到不了 60 fps，所以这里主要看两件事：
            每次变化都能在一个锁帧格子内发出来（延迟），以及发布间隔不会小于一个格子。
  --idle    普通模式，不加任何负载：画面没有变化就不该重写 frame.bin（0 帧）。

用法：
  python web/sim_server.py --probe  --port 8731     # 另开一个终端
  python web/fps_check.py --probe
  python web/fps_check.py --ui --seconds 4
  python web/fps_check.py --idle
"""
from __future__ import annotations

import argparse
import struct
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
SIM_DIR = HERE.parent
FRAME = SIM_DIR / "frame.bin"
EVENTS = SIM_DIR / "events.jsonl"

MAGIC = b"BX3F"
HEADER_SIZE = 32
# Page ids stay numeric-stable (PAGE_SETTINGS=4 kept in enum). Shell remaps
# PAGE_SETTINGS → PAGE_HOME before create, so frame.bin after that path shows
# page=home (1), not settings (4). Name kept for residual/debug decode only.
PAGES = {0: "menu", 1: "home", 2: "gallery", 3: "audio", 4: "settings"}

# UI load coords from ui_menu.c Plan A: 3 tiles Home/Gallery/Audio, 66×66 buttons
# BOTTOM_MID, x offsets {-80,0,80}, y=-12 → landscape centres (80,195) (160,195)
# (240,195). Gallery is the middle tile.
TILE = (160, 195)
ORIENT_SETTLE_S = 0.9  # 转屏要等 400 ms 稳定判定 + 一次面板重配


def read_header():
    """(seq, page, w, h)，拿不到合法帧头时返回 None。只读前 32 字节。"""
    try:
        with open(FRAME, "rb") as fh:
            raw = fh.read(HEADER_SIZE)
    except OSError:
        return None
    if len(raw) < HEADER_SIZE or raw[:4] != MAGIC:
        return None
    w, h, seq, page = struct.unpack_from("<4I", raw, 4)
    return seq, page, w, h


def send(line: str) -> None:
    with open(EVENTS, "ab") as fh:
        fh.write(line.encode("ascii"))


def wait_frames(deadline: float, timeout: float = 0.4):
    """等到有新帧（或超时）为止，返回 (发布时刻, 新 seq) 或 None。"""
    seq = read_header()
    seq = seq[0] if seq else -1
    end = min(deadline, time.perf_counter() + timeout)
    while time.perf_counter() < end:
        cur = read_header()
        if cur is not None and cur[0] != seq:
            return time.perf_counter(), cur[0]
        time.sleep(0.0005)
    return None


def sample(seconds: float):
    """采样：返回 (秒数, 起始 seq, 发布时刻列表, 结束帧头)。"""
    start = read_header()
    if start is None:
        raise SystemExit("frame.bin 读不到合法帧：模拟器没在跑（或在重启中）")
    t0 = time.perf_counter()
    deadline = t0 + seconds
    marks = []
    seq = start[0]
    while True:
        now = time.perf_counter()
        if now >= deadline:
            break
        cur = read_header()
        if cur is not None and cur[0] != seq:
            seq = cur[0]
            marks.append(now)
    return time.perf_counter() - t0, start, marks, read_header()


def report_grid(marks, fps_target: int, tol: float) -> bool:
    """打印帧率/间隔/相位漂移并给出判定。返回是否通过。

    判据看的是"锁住了没有"，而不是每个间隔都等于 16.67 ms：桌面调度下偶尔会晚一个
    格子再补一帧（表现为一长一短两个间隔），真正要保证的是①帧率不超过也不低于锁帧值，
    ②发布时刻相对理想格子不累积漂移。"""
    if len(marks) < 2:
        print("只发布了 %d 帧，样本不足" % len(marks))
        return False
    period = 1000.0 / fps_target
    gaps = [(b - a) * 1000 for a, b in zip(marks, marks[1:])]
    ordered = sorted(gaps)
    window = (marks[-1] - marks[0]) * 1000.0
    fps = (len(marks) - 1) / (marks[-1] - marks[0])
    # 相位漂移：第 k 帧相对"起点 + k 个格子"的偏差，取绝对值最大者
    drift = max(abs((t - marks[0]) * 1000.0 - i * period) for i, t in enumerate(marks))
    print("发布 %d 帧 → %.2f fps（期望 %.0f ±%.1f，窗口 %.0f ms）"
          % (len(marks), fps, fps_target, tol, window))
    print("间隔 ms：min %.2f / 中位 %.2f / p95 %.2f / max %.2f（格子 %.2f ms）"
          % (min(gaps), ordered[len(ordered) // 2],
             ordered[min(len(ordered) - 1, int(len(ordered) * 0.95))], max(gaps), period))
    print("相位漂移 max %.2f ms（%.0f%% 个格子）" % (drift, drift * 100.0 / period))
    ok_rate = abs(fps - fps_target) <= tol
    ok_drift = drift <= period * 1.5
    print("判定：帧率 %s、漂移 %s" % ("OK" if ok_rate else "偏差过大",
                                      "OK" if ok_drift else "超过 1.5 个格子"))
    return ok_rate and ok_drift


def run_probe(args) -> int:
    print("== --probe：校验锁帧本身（模拟器需以 --fps-probe 启动）")
    elapsed, start, marks, end = sample(args.seconds)
    print("采样 %.2fs，seq %d → %s" % (elapsed, start[0], end[0] if end else "?"))
    if not marks:
        print("失败：--fps-probe 下应当持续发布，却一帧都没有（模拟器是不是没带 --fps-probe？）")
        return 1
    return 0 if report_grid(marks, args.fps, args.tol) else 1


def wait_page(target: int, deadline: float, timeout: float = 1.5):
    """等到帧头里的页面变成 target，返回发布该帧的时刻（超时返回 None）。

    用页面字段而不是"下一帧"，是因为图库里还有解码完成后的换图帧：那些不是翻页本身，
    混进来会把延迟量成 200 ms 级的媒体刷新周期。"""
    end = min(deadline, time.perf_counter() + timeout)
    while time.perf_counter() < end:
        cur = read_header()
        if cur is not None and cur[1] == target:
            return time.perf_counter()
        time.sleep(0.0005)
    return None


def run_ui(args) -> int:
    print("== --ui：真实 UI 负载下的发布延迟（UI 只在翻页/换图时重绘）")
    send("orient 0\n")  # 摆成横屏，下面的图标坐标才成立
    time.sleep(ORIENT_SETTLE_S)
    send("key esc\n")  # 先回菜单
    time.sleep(0.2)

    deadline = time.perf_counter() + args.seconds
    touch_ms = []   # 触摸路径：含 host_board 故意多报两拍"按下"（避免快速点击丢拍）
    ui_ms = []      # 纯 UI 路径：key esc 触发的整页重建，没有触摸判定
    while time.perf_counter() < deadline:
        # 触摸翻到图库：按下和抬起要分开，否则中间夹着一次页面重建，点击会被吃掉
        send("down %d %d\n" % TILE)
        time.sleep(0.015)
        t_write = time.perf_counter()
        send("up\n")
        if wait_page(2, deadline) is not None:
            touch_ms.append((time.perf_counter() - t_write) * 1000)
        time.sleep(0.05)
        # 回菜单（纯 UI 路径）
        t_write = time.perf_counter()
        send("key esc\n")
        if wait_page(0, deadline) is not None:
            ui_ms.append((time.perf_counter() - t_write) * 1000)
        time.sleep(0.05)

    def stats(name, values, threshold):
        if not values:
            print("%s：一帧都没等到 —— 失败" % name)
            return None
        ordered = sorted(values)
        median = ordered[len(ordered) // 2]
        print("%s ms：min %.1f / 中位 %.1f / p95 %.1f / max %.1f（阈值 %.0f ms）"
              % (name, min(values), median,
                 ordered[min(len(ordered) - 1, int(len(ordered) * 0.95))], max(values), threshold))
        return median

    print("参考：锁帧格子 %.2f ms + 事件泵 ≤10 ms + 触摸/刷新定时器 ≤10 ms"
          % (1000.0 / args.fps))
    ui_median = stats("key esc → 新页面发布完成（纯 UI 路径）", ui_ms, args.latency_ms)
    stats("按下抬起 → 图库页面发布完成（触摸路径，含多报两拍按下）", touch_ms, args.latency_ms)
    if ui_median is None:
        return 1
    ok = ui_median <= args.latency_ms
    print("判定：纯 UI 路径中位延迟 %s（阈值 %.0f ms）" % ("OK" if ok else "过大", args.latency_ms))
    return 0 if ok else 1


def run_idle(args) -> int:
    print("== --idle：画面静止时不该写 frame.bin")
    elapsed, start, marks, end = sample(args.seconds)
    if marks:
        print("采样 %.2fs 发布了 %d 帧 —— 没有变化就不该重写帧文件，失败" % (elapsed, len(marks)))
        return 1
    print("采样 %.2fs 0 帧，seq 停在 %d —— 通过" % (elapsed, start[0]))
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="量模拟器的发布帧率（屏幕原生帧率锁）")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--probe", action="store_true", help="校验锁帧本身（模拟器需 --fps-probe）")
    mode.add_argument("--ui", action="store_true", help="真实 UI 负载下的内容帧率与延迟（默认）")
    mode.add_argument("--idle", action="store_true", help="不加负载：应当 0 帧")
    ap.add_argument("--seconds", type=float, default=3.0, help="采样时长，默认 3 秒")
    ap.add_argument("--fps", type=int, default=60, help="锁帧值，默认 60（屏幕 FRCTRL2=0Fh）")
    ap.add_argument("--tol", type=float, default=3.0, help="--probe 允许的帧率偏差，默认 ±3 fps")
    ap.add_argument("--latency-ms", type=float, default=60.0,
                    help="--ui 允许的中位延迟，默认 60 ms")
    args = ap.parse_args()

    if args.probe:
        return run_probe(args)
    if args.idle:
        return run_idle(args)
    return run_ui(args)


if __name__ == "__main__":
    sys.exit(main())
