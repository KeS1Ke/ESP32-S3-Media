#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Wi-Fi acceptance harness (ESP32-BOX3-wifi-design.md §4) for box3_sim.

Drives host_wifi.c through sim commands (`wifi aps/scan/connect/drop/rssi/
import/forget/status`) and checks frame.bin flags (PROTOCOL v1.1: bits 2-4
wifi state, bits 5-6 bars) plus wifi_status.json. Steps that need the Wi-Fi
page / on-screen keyboard are SKIPped with a reason, never faked.

Run exclusively: python3 tests/test_wifi.py   (needs ../box3_sim built)
Test passwords are dummies; they appear in events.jsonl by design.
"""
from __future__ import annotations

import json
import os
import struct
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
SIM = HERE.parent
EXE = SIM / "box3_sim"
FRAME = SIM / "frame.bin"
EVENTS = SIM / "events.jsonl"
STATUS = SIM / "wifi_status.json"
NVS = SIM / "nvs_box3_wifi.txt"
SDCARD = SIM / "sdcard"
LOG = SIM / "test_wifi_sim.log"

OFF, IDLE, SCANNING, CONNECTING, CONNECTED, FAILED = range(6)
NAMES = ["OFF", "IDLE", "SCANNING", "CONNECTING", "CONNECTED", "FAILED"]
SECRET = "s3cr3t-Pw!"

results: list[tuple[str, str, str]] = []


def record(step, status, detail=""):
    results.append((step, status, detail))
    print(f"[{status}] {step}" + (f" — {detail}" if detail else ""), flush=True)


def send(line):
    with open(EVENTS, "ab") as fh:
        fh.write((line + "\n").encode("ascii"))


def flags():
    try:
        raw = FRAME.read_bytes()
    except OSError:
        return None
    if len(raw) < 32 or raw[:4] != b"BX3F":
        return None
    f = struct.unpack_from("<7I", raw, 4)[5]
    return {"state": (f >> 2) & 7, "bars": (f >> 5) & 3, "raw": f}


def status(timeout=3.0):
    try:
        STATUS.unlink()
    except FileNotFoundError:
        pass
    send("wifi status")
    end = time.time() + timeout
    while time.time() < end:
        try:
            return json.loads(STATUS.read_text())
        except (OSError, ValueError):
            time.sleep(0.05)
    return None


def wait_state(want, timeout=6.0):
    end = time.time() + timeout
    last = None
    while time.time() < end:
        fl = flags()
        last = fl
        if fl and fl["state"] == want:
            return fl
        time.sleep(0.05)
    return last


def launch():
    FRAME.unlink(missing_ok=True)
    log = open(LOG, "a")
    p = subprocess.Popen([str(EXE), "--dir", str(SIM), "--sdcard", str(SDCARD), "--fps", "30"],
                         cwd=str(SIM), stdout=log, stderr=subprocess.STDOUT)
    end = time.time() + 12
    while time.time() < end and flags() is None and p.poll() is None:
        time.sleep(0.1)
    time.sleep(0.5)  # let pump_events() take its first offset
    return p


def stop(p):
    send("quit")
    try:
        p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p.terminate()
        p.wait(timeout=5)


def step(name, fn):
    try:
        ok, detail = fn()
        record(name, "PASS" if ok else "FAIL", detail)
    except Exception as e:  # noqa: BLE001
        record(name, "FAIL", f"exception {e!r}")


def main() -> int:
    if not EXE.is_file():
        record("0.build", "FAIL", f"missing {EXE}")
        return summary()
    others = subprocess.run(["pgrep", "-f", "box3_sim"], capture_output=True, text=True).stdout.split()
    if others:
        record("0.exclusive", "FAIL", f"another box3_sim is running (pids {others}); not killing it")
        return summary()
    NVS.unlink(missing_ok=True)
    LOG.write_text("")
    EVENTS.write_bytes(b"") if not EVENTS.exists() else None

    p = launch()
    try:
        def s1():
            fl = flags()
            st = status()
            return (fl is not None and fl["state"] == IDLE and st and st["state"] == IDLE,
                    f"boot flags={fl} (no NVS -> IDLE)")
        step("1.boot IDLE, flags bits 2-4 = wifi state", s1)

        def s2():
            send("wifi scan")
            fl = wait_state(SCANNING, 2)
            sawscan = fl and fl["state"] == SCANNING
            fl2 = wait_state(IDLE, 3)
            st = status()
            rs = [a["rssi"] for a in st["scan"]] if st else []
            return (bool(sawscan and fl2 and fl2["state"] == IDLE and len(rs) >= 2 and rs == sorted(rs, reverse=True)
                         and len(rs) <= 20),
                    f"SCANNING seen={bool(sawscan)}, {len(rs)} APs rssi={rs}")
        step("2.scan async -> list sorted by RSSI (<=20)", s2)

        def s3():
            st = status()
            ap = st["scan"][0]["ssid"]
            send(f"wifi connect {ap} {SECRET} 1")
            fl = wait_state(CONNECTING, 1.5)
            t0 = time.time()
            fl2 = wait_state(CONNECTED, 4)
            dt = time.time() - t0
            st = status()
            ok = (fl and fl["state"] == CONNECTING and fl2 and fl2["state"] == CONNECTED and fl2["bars"] == 3
                  and st["ssid"] == ap and st["ip"].startswith("192.168.4.") and 0.4 < dt < 2.5)
            return ok, f"ssid={st['ssid']} ip={st['ip']} bars={fl2 and fl2['bars']} ~{dt:.2f}s"
        step("3.pick AP + password -> CONNECTED, status-bar bits (bars=3)", s3)

        record("3b.UI password entry + status-bar glyph pixels", "SKIP",
               "on-screen keyboard dropped (SoftAP v2 pending); connect driven via `wifi connect`")

        def s4():
            seq0 = status()["seq"]
            send("wifi scan")
            time.sleep(0.25)
            mid = flags()["state"]
            time.sleep(0.8)
            st = status()
            return mid == CONNECTED and st["state"] == CONNECTED and st["seq"] > seq0, \
                f"state during scan={NAMES[mid]}, seq {seq0}->{st['seq']}"
        step("4.scan while CONNECTED keeps CONNECTED, seq bumps", s4)

        def s5():
            send("wifi rssi -80")
            time.sleep(0.4)
            fl = flags()
            st = status()
            send("wifi rssi -48")
            return fl["bars"] == 1 and st["rssi"] == -80, f"bars={fl['bars']} rssi={st['rssi']}"
        step("5.wifi rssi <n> -> bars", s5)

        def s6():
            send("wifi drop")
            fl = wait_state(CONNECTING, 1.5)
            fl2 = wait_state(CONNECTED, 5)
            return bool(fl and fl["state"] == CONNECTING and fl2 and fl2["state"] == CONNECTED), \
                f"after drop {fl and NAMES[fl['state']]} -> {fl2 and NAMES[fl2['state']]}"
        step("6.drop -> auto reconnect (back-off)", s6)

        def s7():
            st = status()
            ap2 = st["scan"][1]["ssid"]
            send(f"wifi connect {ap2} wrong 0")
            fl = wait_state(FAILED, 4)
            return bool(fl and fl["state"] == FAILED and fl["bars"] == 0), f"{ap2} with 'wrong' -> {fl and NAMES[fl['state']]}"
        step("7.wrong password -> FAILED", s7)

        def s8():
            # restore saved good network then restart: NVS must auto-connect
            st = status()
            send(f"wifi connect {st['scan'][0]['ssid']} {SECRET} 1")
            wait_state(CONNECTED, 4)
            raw = NVS.read_text() if NVS.exists() else ""
            return (NVS.exists() and SECRET not in raw and "ns=box3_wifi" in raw and "pass_obf=" in raw,
                    f"{NVS.name} exists, password not plaintext")
        step("8.NVS file box3_wifi, password obfuscated", s8)
    finally:
        stop(p)

    p = launch()
    try:
        def s9():
            fl = wait_state(CONNECTED, 5)
            return bool(fl and fl["state"] == CONNECTED), f"after restart -> {fl and NAMES[fl['state']]}"
        step("9.restart -> auto-connect from simulated NVS", s9)

        record("10.SD wifi.txt import", "SKIP",
               "dropped by commander (SoftAP v2 pending); wifi_import_cfgfile() is a stub")

        def s11():
            send("wifi aps [{\"ssid\":\"OnlyOne\",\"rssi\":-55,\"secure\":0}]")
            send("wifi scan")
            time.sleep(1.0)
            st = status()
            send("wifi aps wifi_aps.json")
            return [a["ssid"] for a in st["scan"]] == ["OnlyOne"], f"scan={st['scan']}"
        step("11.wifi aps <json> replaces AP table", s11)
    finally:
        stop(p)

    log = LOG.read_text(errors="replace")
    leaks = [s for s in (SECRET,) if s in log]
    record("12.no password in sim log", "FAIL" if leaks else "PASS",
           "leaked!" if leaks else "*** only")
    NVS.unlink(missing_ok=True)
    return summary()


def summary() -> int:
    c = {k: sum(1 for r in results if r[1] == k) for k in ("PASS", "FAIL", "SKIP")}
    print(f"SUMMARY: {c['PASS']} PASS / {c['FAIL']} FAIL / {c['SKIP']} SKIP", flush=True)
    return 1 if c["FAIL"] else 0


if __name__ == "__main__":
    sys.exit(main())
