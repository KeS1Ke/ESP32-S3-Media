#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""BOX3 渲染模拟窗口 —— 本地服务端（接口约定 v1，见 ../PROTOCOL.md）。

职责只有转发，没有业务逻辑：

    GET  /            web/sim.html
    GET  /frame.bin   模拟器写的帧，原样转发（Cache-Control: no-store）
                      带 ETag，客户端回 If-None-Match 且未变化时回 304
    GET  /shot.png    当前帧转 PNG（Pillow；缺 Pillow 时 503）
    GET  /state       给命令行/调试用的 JSON 状态
    GET  /health      {"ok": true}
    POST /event       命令原样追加到 events.jsonl，204
    POST /restart     结束并按需重新拉起 box3_sim.exe，202

模拟器按 60 fps 锁帧发布（帧由节拍器按 16.667 ms 网格投递），所以页面每 16 ms
轮询一次；空闲时画面没变，帧文件不会被重写，条件请求直接 304，不必反复传 150 KB。

硬约束（违反任何一条都会让模拟窗口在这台机器上跑不起来）：

* 只用标准库；Pillow 仅用于 /shot.png，且是懒加载，缺了也只影响这一个接口。
* 只监听 127.0.0.1。
* 拉起模拟器时 stdio 一律走**文件重定向**，绝不用管道 ——
  本项目的 DSH 沙箱下管道 stdio 会 EPERM。
* 读 frame.bin 必须容忍「正在被 rename 覆盖」的瞬间：失败按 404 处理，
  不向外抛异常、不给浏览器 500 栈。
* 模拟器不存在时服务端照常提供页面，`/state` 里 running=false，
  `/restart` 等 exe 出现后可以把它拉起来。
"""

from __future__ import annotations

import argparse
import io
import json
import os
import struct
import subprocess
import sys
import threading
import time
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

# ---------------------------------------------------------------- 协议常量

MAGIC = b"BX3F"
HEADER_SIZE = 32  # 4s + 7I
MAX_EVENT_BYTES = 1024  # PROTOCOL §4：请求体 > 1 KB 返回 400
DRAIN_MAX_BYTES = 1 << 20  # 超过这个量级的请求体就不读了，直接断开连接
MAX_DIM = 4096  # 尺寸合理性上限，防止畸形头导致天量分配

# PROTOCOL §1：id → 名字。/state 用这些名字，未知取值给 "unknown"。
# PAGE_SETTINGS=4 枚举保留；壳层重定向到 Home，主菜单 3 格无 Settings 图标。
PAGE_NAMES = ("menu", "home", "gallery", "audio", "settings")
ORIENT_NAMES = ("landscape", "portrait", "landscape_flipped", "portrait_flipped")
MODE_NAMES = ("pics", "video", "text")

LOG_TAIL_BYTES = 4096
LOG_TAIL_LINES = 30
FPS_WINDOW_S = 3.0  # fps 的滑动窗口
FRAME_READ_TRIES = 4  # rename 覆盖瞬间的重试次数
FRAME_READ_DELAY_S = 0.01

# 屏幕原生帧率：ST7789VW 正常模式 FRCTRL2(C6h)=0Fh = 60 Hz（有 ST7789.pdf p.285 的表），
# IDF 的 esp_lcd_panel_st7789 初始化不发 C6h，所以板子就跑在 IC 默认的 60 Hz。
DEFAULT_FPS = 60

DEFAULT_PORT = 8731
HOST = "127.0.0.1"


def log(msg: str) -> None:
    """服务端自身日志：带时间戳，立刻刷出（被重定向时也能按顺序看到）。"""
    print("[%s] %s" % (time.strftime("%H:%M:%S"), msg), flush=True)


def named(table: tuple, value: int) -> str:
    return table[value] if 0 <= value < len(table) else "unknown"


# ------------------------------------------------------------ 帧文件解析


def parse_header(raw: bytes):
    """解析 32 字节头；不是合法帧头就返回 None。"""
    if len(raw) < HEADER_SIZE or raw[:4] != MAGIC:
        return None
    w, h, seq, page, orient, flags, mode = struct.unpack_from("<7I", raw, 4)
    if not (0 < w <= MAX_DIM and 0 < h <= MAX_DIM):
        return None
    return {
        "w": w,
        "h": h,
        "seq": seq,
        "page": page,
        "orientation": orient,
        "flags": flags,
        "mode": mode,
        "need": HEADER_SIZE + w * h * 2,
    }


# --------------------------------------------------------------- 模拟器控制


class SimController:
    """管 box3_sim.exe 的生死，以及它写的 frame.bin / sim.log。"""

    def __init__(self, simdir: str, exe_name: str, fps_target: int = 60, fps_probe: bool = False) -> None:
        self.simdir = simdir
        self.exe_name = exe_name
        self.fps_target = fps_target
        self.fps_probe = fps_probe
        self.frame_path = os.path.join(simdir, "frame.bin")
        self.log_path = os.path.join(simdir, "sim.log")
        self.events_path = os.path.join(simdir, "events.jsonl")
        self._lock = threading.Lock()
        self._proc = None
        self._log_fh = None
        self._fps = deque()  # (monotonic, seq)
        self._fps_lock = threading.Lock()

    # -- 进程 --------------------------------------------------------------

    @property
    def exe_path(self) -> str:
        # os.path.join 遇到绝对路径会丢弃前半段，方便用 --exe 指到别处的探针程序
        return os.path.join(self.simdir, self.exe_name)

    def running(self) -> bool:
        proc = self._proc
        return proc is not None and proc.poll() is None

    def pid(self):
        proc = self._proc
        return proc.pid if proc is not None and proc.poll() is None else None

    def _close_log_locked(self) -> None:
        if self._log_fh is not None:
            try:
                self._log_fh.close()
            except OSError:
                pass
            self._log_fh = None

    def start(self) -> bool:
        """确保模拟器在跑。exe 不存在时只记日志，绝不抛异常。"""
        exe = self.exe_path
        with self._lock:
            if self.running():
                return True
            if self._proc is not None:  # 上一次已经退出，收尾
                self._proc = None
            self._close_log_locked()

            if not os.path.isfile(exe):
                log("模拟器未启动：找不到 %s" % exe)
                log("  编译出可执行文件后，点页面上的「重启模拟器」或 POST /restart 即可拉起。")
                for spike_name in ("spike", "spike.exe"):
                    spike = os.path.join(self.simdir, spike_name)
                    if os.path.isfile(spike):
                        log("  提示：该目录里有 %s，想先跑 spike 版本可用 --exe %s" % (spike_name, spike_name))
                        break
                return False

            try:
                fh = open(self.log_path, "ab", buffering=0)
            except OSError as exc:
                log("模拟器未启动：打不开日志 %s（%s）" % (self.log_path, exc))
                return False
            try:
                # stdout/stderr 都指向日志文件；stdin 给空设备（都是文件句柄，不是管道）。
                argv = [exe, "--fps", str(self.fps_target)]
                if self.fps_probe:
                    argv.append("--fps-probe")
                proc = subprocess.Popen(
                    argv,
                    cwd=self.simdir,
                    stdin=subprocess.DEVNULL,
                    stdout=fh,
                    stderr=subprocess.STDOUT,
                    close_fds=True,
                )
            except OSError as exc:
                fh.close()
                log("拉起模拟器失败：%s（%s）" % (exe, exc))
                return False

            self._log_fh = fh
            self._proc = proc
            log("已启动模拟器 pid=%d  →  %s（日志 %s）" % (proc.pid, exe, self.log_path))
            return True

    def stop(self, timeout: float = 3.0) -> bool:
        """结束模拟器；返回是否真的有进程被结束。"""
        with self._lock:
            proc, self._proc = self._proc, None
        if proc is None:
            self._close_log_locked()
            return False
        if proc.poll() is None:
            log("结束模拟器 pid=%d" % proc.pid)
            proc.terminate()
            try:
                proc.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                log("pid=%d 不响应 terminate，强杀" % proc.pid)
                proc.kill()
                try:
                    proc.wait(timeout=timeout)
                except subprocess.TimeoutExpired:
                    log("pid=%d 仍在运行（交给系统回收）" % proc.pid)
        self._close_log_locked()
        return True

    def restart(self) -> bool:
        self.stop()
        return self.start()

    # -- 帧 ----------------------------------------------------------------

    def read_frame(self):
        """读整个 frame.bin；没有（或暂时读不到/不是合法帧）返回 None。"""
        for attempt in range(FRAME_READ_TRIES):
            try:
                with open(self.frame_path, "rb") as fh:
                    raw = fh.read()
            except OSError:
                raw = None
            if raw is not None:
                info = parse_header(raw)
                if info is not None:
                    self.note_frame(info["seq"])
                    return raw, info
            if attempt + 1 < FRAME_READ_TRIES:
                # 模拟器是「写 tmp 再 rename」，正常不会读到半个文件；
                # 但杀软/索引器偶尔会让 open 短暂失败，等一下再试。
                time.sleep(FRAME_READ_DELAY_S)
        return None

    def note_frame(self, seq: int) -> None:
        now = time.monotonic()
        with self._fps_lock:
            if self._fps and seq < self._fps[-1][1]:  # 模拟器重启，seq 归零
                self._fps.clear()
            if self._fps and self._fps[-1][1] == seq:
                return
            self._fps.append((now, seq))
            while len(self._fps) > 1 and now - self._fps[0][0] > FPS_WINDOW_S:
                self._fps.popleft()

    def fps(self):
        """最近窗口内**新帧**的速率。窗口内最后一帧已经过期（画面静止）时给 0.0，
        这样 /state 不会一直挂着上次的 60。"""
        with self._fps_lock:
            if len(self._fps) < 2:
                return 0.0
            (t0, s0), (t1, s1) = self._fps[0], self._fps[-1]
        if time.monotonic() - t1 > FPS_WINDOW_S:
            return 0.0
        dt = t1 - t0
        if dt <= 0 or s1 < s0:
            return 0.0
        return round((s1 - s0) / dt, 1)

    def log_tail(self) -> str:
        try:
            with open(self.log_path, "rb") as fh:
                fh.seek(0, os.SEEK_END)
                size = fh.tell()
                fh.seek(max(0, size - LOG_TAIL_BYTES))
                text = fh.read().decode("utf-8", "replace")
        except OSError:
            return ""
        lines = text.splitlines()
        return "\n".join(lines[-LOG_TAIL_LINES:])

    # -- 事件 --------------------------------------------------------------

    def append_event(self, body: bytes) -> None:
        """原样追加一行（末尾没换行就补一个，保证 events.jsonl 是行式的）。"""
        with self._lock:
            with open(self.events_path, "ab") as fh:
                fh.write(body)
                if not body.endswith(b"\n"):
                    fh.write(b"\n")
                fh.flush()

    # -- /state ------------------------------------------------------------

    def state(self) -> dict:
        out = {
            "running": self.running(),
            "seq": None,
            "w": None,
            "h": None,
            "page": None,
            "orientation": None,
            "mode": None,
            "fps": None,
            "fps_target": self.fps_target,
            "fps_probe": self.fps_probe,
            "log_tail": self.log_tail(),
        }
        got = self.read_frame()
        if got is None:
            return out
        info = got[1]
        out.update(
            seq=info["seq"],
            w=info["w"],
            h=info["h"],
            page=named(PAGE_NAMES, info["page"]),
            orientation=named(ORIENT_NAMES, info["orientation"]),
            mode=named(MODE_NAMES, info["mode"]),
            fps=self.fps(),
        )
        return out


# ---------------------------------------------------------------- HTTP 层


class Handler(BaseHTTPRequestHandler):
    server_version = "box3-sim-server/1"
    protocol_version = "HTTP/1.1"  # 页面每 60ms 轮询一次，长连接省事
    ctrl: SimController = None  # 由 main() 注入
    html_path: str = None

    # -- 工具 --------------------------------------------------------------

    def log_message(self, fmt, *args):  # 默认日志带客户端地址，够用了
        log("%s - %s" % (self.address_string(), fmt % args))

    def _respond(self, code, body=b"", ctype="text/plain; charset=utf-8", extra=None):
        if isinstance(body, str):
            body = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        for name, value in (extra or {}).items():
            self.send_header(name, value)
        if self.close_connection:
            self.send_header("Connection", "close")
        self.end_headers()
        if body:
            self.wfile.write(body)

    def _json(self, code, obj):
        self._respond(code, json.dumps(obj, ensure_ascii=False).encode("utf-8"),
                      "application/json; charset=utf-8")

    # -- GET ---------------------------------------------------------------

    def do_GET(self):
        path = self.path.split("?", 1)[0].rstrip("/") or "/"
        try:
            if path == "/":
                self._serve_page()
            elif path == "/frame.bin":
                self._serve_frame()
            elif path == "/shot.png":
                self._serve_shot()
            elif path == "/state":
                self._json(200, self.ctrl.state())
            elif path == "/health":
                self._json(200, {"ok": True})
            else:
                self._respond(404, "no such path: %s\n" % path)
        except Exception as exc:  # 兜底：任何意外都别把栈甩给浏览器
            log("处理 %s 出错：%r" % (self.path, exc))
            try:
                self._respond(500, "server error: %r\n" % (exc,))
            except OSError:
                pass

    def _serve_page(self):
        try:
            with open(self.html_path, "rb") as fh:
                body = fh.read()
        except OSError as exc:
            self._respond(500, "读不到 sim.html: %s\n" % exc)
            return
        self._respond(200, body, "text/html; charset=utf-8")

    def _frame_etag(self):
        """给 frame.bin 算校验值：帧序号 + 大小 + 纳秒修改时间（只读 32 字节头）。

        seq 在同一进程内每发布一帧 +1，所以同一毫秒内连发两帧也能区分开 —— 不能只靠
        修改时间：Windows 的文件时间戳精度可能只有十几毫秒，而 60 fps 正好是 16.7 ms。
        大小与 ns 修改时间用来覆盖「模拟器重启后 seq 归零」的情况。画面没变时帧文件根本
        不重写，校验值自然不变。取不到合法帧头时返回 None（调用方按 404 处理）。"""
        try:
            st = os.stat(self.ctrl.frame_path)
            with open(self.ctrl.frame_path, "rb") as fh:
                info = parse_header(fh.read(HEADER_SIZE))
        except OSError:
            return None
        if info is None:
            return None
        return '"%d-%d-%d"' % (info["seq"], st.st_size, st.st_mtime_ns)

    def _serve_frame(self):
        etag = self._frame_etag()
        if etag is None:
            self._respond(404, "frame.bin 还没有可用的帧（模拟器未写或正在被覆盖）\n")
            return
        if self.headers.get("If-None-Match") == etag:
            # 304 不带正文，也就没有 Content-Length 可发：客户端知道 304 无体。
            self.send_response(304)
            self.send_header("ETag", etag)
            self.send_header("Cache-Control", "no-store")
            if self.close_connection:
                self.send_header("Connection", "close")
            self.end_headers()
            return
        got = self.ctrl.read_frame()
        if got is None:
            self._respond(404, "frame.bin 还没有可用的帧（模拟器未写或正在被覆盖）\n")
            return
        self._respond(200, got[0], "application/octet-stream", extra={"ETag": etag})

    def _serve_shot(self):
        got = self.ctrl.read_frame()
        if got is None:
            self._respond(404, "frame.bin 还没有可用的帧（模拟器未写或正在被覆盖）\n")
            return
        raw, info = got
        if len(raw) < info["need"]:
            self._respond(404, "帧不完整：%d 字节，期望 %d\n" % (len(raw), info["need"]))
            return
        try:
            from PIL import Image  # 懒加载：没装 Pillow 也只影响这一个接口
        except ImportError:
            self._respond(503, "没装 Pillow，无法转 PNG（pip install pillow）\n")
            return
        w, h = info["w"], info["h"]
        # RGB565 小端 == Pillow 的 "BGR;16" 原始模式（5 蓝 / 6 绿 / 5 红），
        # 由 C 解码，比 Python 逐像素快两个数量级。
        img = Image.frombytes("RGB", (w, h), raw[HEADER_SIZE:info["need"]], "raw", "BGR;16")
        buf = io.BytesIO()
        img.save(buf, "PNG")
        self._respond(200, buf.getvalue(), "image/png")

    # -- POST --------------------------------------------------------------

    def do_POST(self):
        path = self.path.split("?", 1)[0].rstrip("/") or "/"
        try:
            if path == "/event":
                self._post_event()
            elif path == "/restart":
                self._post_restart()
            else:
                self._respond(404, "no such path: %s\n" % path)
        except Exception as exc:
            log("处理 %s 出错：%r" % (self.path, exc))
            try:
                self._respond(500, "server error: %r\n" % (exc,))
            except OSError:
                pass

    def _read_body(self):
        """读请求体。**超限也要读完**：留着未读数据就回包，会在 Windows 上
        以 RST 断开（客户端拿到 ConnectionResetError 而不是 400）。"""
        try:
            length = int(self.headers.get("Content-Length") or 0)
        except ValueError:
            self.close_connection = True
            return None, "Content-Length 不是数字"
        if length < 0:
            self.close_connection = True
            return None, "Content-Length 为负"
        if length > DRAIN_MAX_BYTES:
            # 夸张的请求体不硬吞：明确断开这条连接
            self.close_connection = True
            return None, "请求体过大（%d > %d 字节）" % (length, MAX_EVENT_BYTES)
        body = self.rfile.read(length) if length else b""
        if len(body) != length:
            self.close_connection = True
            return None, "请求体不完整"
        if length > MAX_EVENT_BYTES:
            return None, "请求体过大（%d > %d 字节）" % (length, MAX_EVENT_BYTES)
        return body, None

    def _post_event(self):
        body, err = self._read_body()
        if err is not None:
            self._respond(400, err + "\n")
            return
        if not body.strip():
            self._respond(400, "空命令\n")
            return
        # PROTOCOL §4：含换行以外的控制字符 → 400（\r 也在拒绝之列，命令是行式的）
        bad = next((b for b in body if (b < 0x20 and b != 0x0A) or b == 0x7F), None)
        if bad is not None:
            self._respond(400, "命令里有非法控制字符 0x%02x\n" % bad)
            return
        self.ctrl.append_event(body)
        # 204：无正文，也就不用 Content-Length
        self.send_response(204)
        self.send_header("Cache-Control", "no-store")
        self.end_headers()

    def _post_restart(self):
        started = self.ctrl.restart()
        self._json(202, {"ok": True, "running": started, "pid": self.ctrl.pid()})


# ------------------------------------------------------------------- main


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="BOX3 渲染模拟窗口 本地服务端（协议 v1）")
    ap.add_argument("--port", type=int, default=DEFAULT_PORT,
                    help="监听端口，默认 %d" % DEFAULT_PORT)
    ap.add_argument("--dir", default=None,
                    help="模拟器目录（frame.bin / events.jsonl / sim.log 所在处）；"
                         "默认是 web/ 的上一级目录，与本脚本放在一起，与当前工作目录无关")
    ap.add_argument("--exe", default=("box3_sim.exe" if sys.platform.startswith("win") else "box3_sim"),
                    help="模拟器可执行文件名（也可给绝对路径）；默认 box3_sim.exe / box3_sim")
    ap.add_argument("--fps", type=int, default=DEFAULT_FPS,
                    help="锁帧值，透传给模拟器的 --fps（屏幕原生帧率，默认 %d；0 = 不锁帧）"
                         % DEFAULT_FPS)
    ap.add_argument("--probe", action="store_true",
                    help="透传 --fps-probe：忽略画面是否变化、按锁帧节奏持续发布，"
                         "供 fps_check.py --probe 校验锁帧本身（测试用）")
    args = ap.parse_args(argv)

    # The simulator directory is where this script's own parent lives, so the
    # server does not depend on the caller's working directory (running it from
    # inside the simulator folder itself used to double that path and hide the exe).
    default_simdir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    simdir = os.path.abspath(args.dir if args.dir else default_simdir)
    if not os.path.isdir(simdir):
        os.makedirs(simdir, exist_ok=True)
        log("目录不存在，已创建：%s" % simdir)

    webdir = os.path.dirname(os.path.abspath(__file__))
    html_path = os.path.join(webdir, "sim.html")
    if not os.path.isfile(html_path):
        log("警告：找不到 %s，GET / 会返回 500" % html_path)

    ctrl = SimController(simdir, args.exe, fps_target=args.fps, fps_probe=args.probe)
    Handler.ctrl = ctrl
    Handler.html_path = html_path

    httpd = ThreadingHTTPServer((HOST, args.port), Handler)
    httpd.daemon_threads = True
    log("模拟窗口服务：http://%s:%d/   （模拟器目录 %s，锁帧 %s）"
        % (HOST, args.port, simdir, args.fps if args.fps > 0 else "关闭"))
    ctrl.start()  # exe 不在时只记日志，服务照常

    try:
        httpd.serve_forever(poll_interval=0.2)
    except KeyboardInterrupt:
        log("收到中断，退出")
    finally:
        httpd.shutdown()
        httpd.server_close()
        ctrl.stop()
        log("服务已停止")
    return 0


if __name__ == "__main__":
    sys.exit(main())
