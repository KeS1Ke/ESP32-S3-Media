#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Wi-Fi v2 acceptance harness (ESP32-BOX3-wifi-design.md v2.0 §10) for box3_sim.

STA side is driven through sim commands (`wifi aps/drop/rssi/scan/status`),
provisioning through the real local portal on 127.0.0.1:8732 and
`wifi prov start|stop|seed`, `wifi clock +<s>`. frame.bin flags (PROTOCOL
v1.2): bits 2-4 STA state, 5-6 bars, 7-9 prov state.

The SoftAP password / token are never printed by this harness; it predicts
them from the seeded RNG only to grep every output file for leaks.
Run exclusively: python3 tests/test_wifi.py   (needs ../box3_sim built)
"""
from __future__ import annotations

import http.client as httpc
import json
import re
import struct
import subprocess
import sys
import time
import urllib.parse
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
PORT = 8732
HOST = f"127.0.0.1:{PORT}"

IDLE, SCANNING, CONNECTING, CONNECTED, FAILED = 1, 2, 3, 4, 5
P_OFF, P_WAIT, P_CLIENT, P_CONN, P_DONE, P_FAIL, P_TIMEOUT = range(7)
STA_PASS = "Witch501-pass"
SEEDS = [11, 22, 33, 44]

results: list[tuple[str, str, str]] = []
secrets: set[str] = {STA_PASS}


def record(step, status, detail=""):
    results.append((step, status, detail))
    print(f"[{status}] {step}" + (f" — {detail}" if detail else ""), flush=True)


# ---- RNG mirror of host_wifi_portal.c (only to know what must never leak) ----
ALPHA = "23456789abcdefghijkmnopqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ"
M64 = (1 << 64) - 1


def predict(seed):
    s = (0x9E3779B97F4A7C15 ^ seed) & M64 or 1
    def rnd():
        nonlocal s
        s ^= (s << 13) & M64; s ^= s >> 7; s ^= (s << 17) & M64
        return (s >> 16) & 0xFFFFFFFF
    pw = "".join(ALPHA[rnd() % len(ALPHA)] for _ in range(8))
    tok = "".join(f"{rnd() & 0xff:02x}" for _ in range(16))
    return pw, tok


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
    return {"sta": (f >> 2) & 7, "bars": (f >> 5) & 3, "prov": (f >> 7) & 7}


def wait_flag(key, want, timeout=6.0):
    end = time.time() + timeout
    fl = None
    while time.time() < end:
        fl = flags()
        if fl and fl[key] == want:
            return True
        time.sleep(0.05)
    return False


def status(timeout=3.0):
    STATUS.unlink(missing_ok=True)
    send("wifi status")
    end = time.time() + timeout
    while time.time() < end:
        try:
            return json.loads(STATUS.read_text())
        except (OSError, ValueError):
            time.sleep(0.05)
    return None


def http(method, path, body=None, host=HOST, raw_body=None):
    c = httpc.HTTPConnection("127.0.0.1", PORT, timeout=3)
    hdrs = {"Host": host}
    data = raw_body
    if body is not None:
        data = urllib.parse.urlencode(body).encode()
    if data is not None:
        hdrs["Content-Type"] = "application/x-www-form-urlencoded"
    c.request(method, path, body=data, headers=hdrs)
    r = c.getresponse()
    out = (r.status, dict(r.getheaders()), r.read().decode("utf-8", "replace"))
    c.close()
    return out


def post_connect(ssid, pw, token, host=HOST):
    return http("POST", "/connect", {"ssid": ssid, "pass": pw, "token": token}, host=host)


def portal_closed_never_202(token, ssid="Strike-Witches-501"):
    """True if the port is closed or POST /connect does not return 202."""
    try:
        code = post_connect(ssid, STA_PASS, token)[0]
    except OSError:
        return True, "refused"
    return code != 202, f"HTTP {code}"


def wait_portal(up=True, timeout=4.0):
    end = time.time() + timeout
    while time.time() < end:
        try:
            http("GET", "/status")
            ok = True
        except OSError:
            ok = False
        if ok == up:
            return True
        time.sleep(0.1)
    return False


def get_token():
    code, _, body = http("GET", "/")
    m = re.findall(r"[0-9a-f]{32}", body)
    return code, body, (m[0] if m else None)


def wait_status_json(want, timeout=4.0):
    end = time.time() + timeout
    st = None
    while time.time() < end:
        st = json.loads(http("GET", "/status")[2])
        if st["state"] == want:
            return st
        time.sleep(0.1)
    return st


def launch():
    FRAME.unlink(missing_ok=True)
    p = subprocess.Popen([str(EXE), "--dir", str(SIM), "--sdcard", str(SDCARD), "--fps", "30"],
                         cwd=str(SIM), stdout=open(LOG, "a"), stderr=subprocess.STDOUT)
    end = time.time() + 12
    while time.time() < end and flags() is None and p.poll() is None:
        time.sleep(0.1)
    time.sleep(0.6)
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
        record(name, "FAIL", f"exception {type(e).__name__}: {e}")


def main() -> int:
    if not EXE.is_file():
        record("0.build", "FAIL", f"missing {EXE}")
        return summary()
    others = subprocess.run(["pgrep", "-f", "box3_sim"], capture_output=True, text=True).stdout.split()
    if others:
        record("0.exclusive", "FAIL", f"another box3_sim is running (pids {others}); not killing it")
        return summary()
    for s in SEEDS:
        pw, tok = predict(s)
        secrets.update({pw, tok})
    NVS.unlink(missing_ok=True)
    LOG.write_text("")
    ctx = {}

    # The very first prov start happens inside wifi_init() before we can seed, so
    # its token is learned from GET / and its AP password is unknown here; restart
    # it immediately with a seed so every later session is predictable.
    p = launch()
    try:
        def s1():
            fl = None
            t0 = time.time()
            while fl is None and time.time() - t0 < 6.0:   # wait for first frame.bin
                fl = flags()
                if fl is None:
                    time.sleep(0.05)
            st = status()
            ok = fl and fl["sta"] == IDLE and fl["prov"] in (P_WAIT, P_CLIENT) and st["prov"]["portal_open"] == 1 \
                and re.fullmatch(r"BOX3-[0-9A-F]{4}", st["prov"]["ap_ssid"]) and st["prov"]["ap_pass_len"] == 8 \
                and st["prov"]["seconds_left"] > 290
            return bool(ok), f"no NVS -> STA IDLE, prov={fl and fl['prov']}, ap={st['prov']['ap_ssid']}, pw len 8"
        step("1.boot without creds auto-starts provisioning", s1)

        def s2():
            code, body, tok0 = get_token()
            ctx["tok_boot"] = tok0
            secrets.add(tok0 or "")
            send(f"wifi prov seed {SEEDS[0]}")
            send("wifi prov stop")
            time.sleep(0.3)
            send("wifi prov start")
            time.sleep(0.3)
            code, body, tok = get_token()
            ctx["tok"] = tok
            exp = predict(SEEDS[0])[1]
            ok = code == 200 and tok == exp and "{{TOKEN}}" not in body and tok != tok0
            src = "portal.html" if "sim fallback" not in body else "built-in fallback page"
            ctx["served_real"] = "sim fallback" not in body
            return ok, f"200, token embedded and regenerated per start, {{{{TOKEN}}}} replaced ({src})"
        step("2.GET / has fresh token per prov start", s2)

        def s3():
            bad = []
            for path in ("/generate_204", "/gen_204", "/hotspot-detect.html", "/library/test/success.html",
                         "/connecttest.txt", "/ncsi.txt", "/redirect", "/canonical.html", "/success.txt", "/nope"):
                code, h, _ = http("GET", path)
                if code != 302 or h.get("Location") != "http://192.168.4.1/":
                    bad.append((path, code))
            code, h, _ = http("GET", "/", host="evil.example")
            if code != 302:
                bad.append(("/ forged host", code))
            return not bad, f"10 probe/unknown paths + forged-Host GET -> 302 http://192.168.4.1/ bad={bad}"
        step("3.captive probes 302", s3)

        def s4():
            code, _, body = http("GET", "/scan", host="192.168.4.1")
            js = json.loads(body)
            rs = [a["rssi"] for a in js["aps"]]
            send('wifi aps [{"ssid":"NewOne","rssi":-30,"secure":1}]')
            time.sleep(0.3)
            cached = [a["ssid"] for a in json.loads(http("GET", "/scan")[2])["aps"]]
            send("wifi clock +11")
            time.sleep(0.2)
            fresh = [a["ssid"] for a in json.loads(http("GET", "/scan")[2])["aps"]]
            send("wifi aps wifi_aps.json")
            send("wifi clock +11")
            time.sleep(0.3)
            http("GET", "/scan")
            ok = code == 200 and js["token"] == ctx["tok"] and rs == sorted(rs, reverse=True) and len(rs) == 6 \
                and "NewOne" not in cached and fresh == ["NewOne"]
            return ok, f"Host 192.168.4.1 ok, {len(rs)} APs sorted, token ok, 10 s cache honoured"
        step("4./scan JSON + 10 s rescan limit", s4)

        def s5():
            t = ctx["tok"]
            r_tok = post_connect("Strike-Witches-501", STA_PASS, "0" * 32)[0]
            r_host = post_connect("Strike-Witches-501", STA_PASS, t, host="evil.example")[0]
            r_boot = post_connect("Strike-Witches-501", STA_PASS, ctx["tok_boot"])[0]
            r_big = http("POST", "/connect", raw_body=b"ssid=a&pass=" + b"x" * 300 + b"&token=" + t.encode())[0]
            c400, _, b400 = post_connect("Strike-Witches-501", "short7!", t)
            c400b, _, _ = post_connect("", STA_PASS, t)
            r_empty = http("POST", "/connect", raw_body=b"")[0]
            r_empty_host = http("POST", "/connect", raw_body=b"", host="evil.example")[0]
            ok = r_tok == 403 and r_host == 403 and r_boot == 403 and r_big == 413 and c400 == 400 \
                and c400b == 400 and "short7!" not in b400 \
                and r_empty == 400 and r_empty_host == 403
            return ok, f"bad token {r_tok}, forged Host {r_host}, old token {r_boot}, 300B body {r_big}, short pass {c400} (not echoed), empty ssid {c400b}, empty body {r_empty}, empty body+bad Host {r_empty_host}"
        step("5.POST /connect 403/413/400 rules", s5)

        def s6():
            raw = http("GET", "/status", host="anything")[2]
            st = json.loads(raw)
            return ctx["tok"] not in raw and set(st) == {"state", "ip", "reason"}, f"/status={raw} (no Host check, no token)"
        step("6./status shape, no token", s6)

        # Sim auth-failure trigger: a password ending in "wrong" (the portal's
        # 8-63 length rule rules out the bare "wrong"); unknown SSID -> no_ap.
        def s7b():
            t = ctx["tok"]
            c1 = post_connect("Romagna-Base", "pass-wrong", t)[0]
            c_busy = post_connect("Romagna-Base", "whatever123", t)[0]
            st = wait_status_json("failed", 3)
            fl_ok = wait_flag("prov", P_FAIL, 2)
            open_ = wait_portal(True, 1)
            c2 = post_connect("Ghost-Net", STA_PASS, t)[0]
            st2 = wait_status_json("failed", 3)
            time.sleep(0.2)
            st2 = json.loads(http("GET", "/status")[2])
            ok = c1 == 202 and c_busy == 409 and st["reason"] == "auth" and fl_ok and open_ and c2 == 202 \
                and st2["reason"] == "no_ap"
            return ok, f"202, 409 while connecting, failed/auth, AP still open, unknown SSID -> failed/{st2['reason']}"
        step("7.wrong password -> FAILED(auth), AP stays open; 409; no_ap", s7b)

        def s8():
            t = ctx["tok"]
            c = post_connect("Strike-Witches-501", STA_PASS, t)[0]
            st = wait_status_json("connected", 3)
            sta_ok = wait_flag("sta", CONNECTED, 2)
            done = wait_flag("prov", P_DONE, 1)
            still_open = wait_portal(True, 0.5)
            closed = wait_portal(False, 5)
            never, why = portal_closed_never_202(t)
            raw = NVS.read_text() if NVS.exists() else ""
            ok = c == 202 and st["state"] == "connected" and st["ip"].startswith("192.168.4.") and sta_ok and done \
                and still_open and closed and never and "ns=box3_wifi" in raw and STA_PASS not in raw \
                and "ssid=Strike-Witches-501" in raw
            return ok, f"202 -> connected ip={st['ip']}, NVS written (obfuscated), portal closed after ~3 s, POST after close: {why}"
        step("8.correct creds -> DONE, NVS, AP closes 3 s later, no 202 after", s8)

        def s9():
            seq0 = status()["seq"]
            send("wifi scan")
            time.sleep(0.25)
            mid = flags()["sta"]
            time.sleep(0.8)
            st = status()
            send("wifi rssi -80")
            time.sleep(0.3)
            bars = flags()["bars"]
            send("wifi rssi -48")
            send("wifi drop")
            dropped = wait_flag("sta", CONNECTING, 1.5)
            back = wait_flag("sta", CONNECTED, 5)
            ok = mid == CONNECTED and st["seq"] > seq0 and bars == 1 and dropped and back
            return ok, f"scan keeps CONNECTED (seq {seq0}->{st['seq']}), rssi -80 -> {bars} bar, drop -> reconnect"
        step("9.STA: scan while connected, rssi bars, drop -> auto reconnect", s9)
    finally:
        stop(p)

    p = launch()
    try:
        def s10():
            ok = wait_flag("sta", CONNECTED, 5)
            fl = flags()
            return ok and fl["prov"] == P_OFF and not wait_portal(True, 0.5), f"restart -> CONNECTED from NVS, prov OFF, portal not listening"
        step("10.restart -> auto-connect from NVS, no auto prov", s10)

        def s11():
            send(f"wifi prov seed {SEEDS[1]}")
            send("wifi prov start")
            up = wait_portal(True, 3)
            _, _, t = get_token()
            sta_kept = flags()["sta"] == CONNECTED
            send("wifi clock +301")
            to = wait_flag("prov", P_TIMEOUT, 3)
            closed = wait_portal(False, 3)
            never, why = portal_closed_never_202(t)
            ok = up and t == predict(SEEDS[1])[1] and sta_kept and to and closed and never
            return ok, f"APSTA keeps STA CONNECTED; clock +301 s -> TIMEOUT, portal closed, POST: {why}"
        step("11.manual prov while connected; 5-min timeout closes AP", s11)

        def s12():
            send(f"wifi prov seed {SEEDS[2]}")
            send("wifi prov start")
            wait_portal(True, 3)
            _, _, t = get_token()
            codes = []
            for i in range(5):
                codes.append(post_connect("Ghost-Net", STA_PASS, t)[0])
                end = time.time() + 3
                while time.time() < end:
                    try:
                        if json.loads(http("GET", "/status")[2])["state"] == "failed":
                            break
                    except OSError:
                        break
                    time.sleep(0.1)
            closed = wait_portal(False, 3)
            wait_flag("prov", P_FAIL, 2)
            wait_flag("sta", CONNECTED, 2)
            fl = flags()
            never, why = portal_closed_never_202(t)
            ok = codes == [202] * 5 and closed and fl["prov"] == P_FAIL and never and fl["sta"] == CONNECTED
            return ok, f"5 failed submits {codes} -> closed={closed} prov={fl['prov']} sta={fl['sta']}, POST: {why}"
        step("12.5 failed submissions close the AP", s12)

        def s13():
            send(f"wifi prov seed {SEEDS[3]}")
            send("wifi prov start")
            wait_portal(True, 3)
            st = status()
            send("wifi prov stop")
            closed = wait_portal(False, 3)
            fl = flags()
            ok = closed and fl["prov"] == P_OFF and st["prov"]["ap_pass_len"] == 8
            return ok, "wifi prov stop -> portal closed, prov OFF"
        step("13.prov stop closes the AP", s13)
    finally:
        stop(p)

    def s14():
        leaks = []
        files = [p for p in SIM.iterdir() if p.is_file() and p.suffix in (".log", ".json", ".jsonl", ".txt", ".tmp")]
        for f in files:
            txt = f.read_text(errors="replace")
            for s in secrets:
                if s and s in txt:
                    leaks.append(f"{f.name}")
        return not leaks, f"{len(files)} files scanned for {len(secrets)} secrets (STA pass, 4 predicted SoftAP pw+token, boot token): leaks={sorted(set(leaks))}"
    step("14.no plaintext password/SoftAP password/token in any sim output", s14)

    record("15.screen shows QR + AP name/password", "SKIP",
           "needs Settings -> Wi-Fi tap coordinates + pixel check of the QR area; not automated in this round (LV_USE_QRCODE now on in sim)")
    ph = SIM.parent / "components/wifi/web/portal.html"
    if not ph.exists():
        record("16.portal.html served", "SKIP", "components/wifi/web/portal.html (卢基尼) not present; built-in fallback served")
    else:
        raw = ph.read_bytes()
        ext = re.findall(rb"(?:src|href)\s*=\s*[\"']?https?://", raw)
        ok = len(raw) <= 8192 and b"{{TOKEN}}" in raw and not ext and ctx.get("served_real")
        record("16.portal.html served (<=8 KB, {{TOKEN}}, no external src/href)", "PASS" if ok else "FAIL",
               f"{len(raw)} bytes, external refs={len(ext)}, served by sim={ctx.get('served_real')}")
    NVS.unlink(missing_ok=True)
    STATUS.unlink(missing_ok=True)
    return summary()


def summary() -> int:
    c = {k: sum(1 for r in results if r[1] == k) for k in ("PASS", "FAIL", "SKIP")}
    print(f"SUMMARY: {c['PASS']} PASS / {c['FAIL']} FAIL / {c['SKIP']} SKIP", flush=True)
    return 1 if c["FAIL"] else 0


if __name__ == "__main__":
    sys.exit(main())
