#!/usr/bin/env python3
"""Real UI/controllers + local portal, delayed fake usage fetch; no real API keys."""
from pathlib import Path
from http.client import HTTPConnection
import json
import os
import struct
import subprocess
import tempfile
import time
import urllib.parse

SIM = Path(__file__).resolve().parents[1]
EXE = SIM / ("box3_sim.exe" if os.name == "nt" else "box3_sim")

def run():
    with tempfile.TemporaryDirectory(prefix='box3-plan-') as temporary:
        directory = Path(temporary)
        events = directory / 'events.jsonl'
        events.write_text('')
        log = directory / 'sim.log'
        env = dict(os.environ, BX3_WIFI_APS=str(SIM / 'wifi_aps.json'),
                   BOX3_SIM_USAGE_JSON=str(SIM / 'fixtures/usage_ok.json'),
                   BOX3_SIM_USAGE_DELAY_MS='1500', BOX3_SIM_SETTINGS=str(directory / 'settings.txt'))
        env.pop('BOX3_SIM_USAGE_KEY', None)
        with log.open('w') as output:
            proc = subprocess.Popen([str(EXE), '--dir', temporary],
                                    cwd=SIM, env=env, stdout=output, stderr=output)
        passed = 0

        def send(line):
            with events.open('a') as f: f.write(line + '\n')

        def frame():
            data = (directory / 'frame.bin').read_bytes()
            return struct.unpack_from('<7I', data, 4)

        def until(predicate, timeout=6):
            end = time.monotonic() + timeout
            while time.monotonic() < end:
                assert proc.poll() is None, 'simulator exited'
                try:
                    if predicate(): return
                except (OSError, json.JSONDecodeError): pass
                time.sleep(.04)
            # Keep a frame/log for diagnosing actual UI failures, without keys.
            artifacts = SIM / 'test_plan_artifacts'
            artifacts.mkdir(exist_ok=True)
            (artifacts / 'frame.bin').write_bytes((directory / 'frame.bin').read_bytes())
            (artifacts / 'sim.log').write_text(log.read_text())
            raise AssertionError(f'condition deadline, frame={frame()}')

        def check(label):
            nonlocal passed
            passed += 1
            print('PASS', label, flush=True)

        def click(x, y):
            send(f'down {x} {y}')
            time.sleep(.07)
            send('up')
            time.sleep(.15)

        def http(path, values=None, host='127.0.0.1:8732', raw=None):
            c = HTTPConnection('127.0.0.1', 8732, timeout=2)
            body = raw if raw is not None else urllib.parse.urlencode(values) if values is not None else None
            c.request('POST' if body is not None else 'GET', path, body,
                      {'Host': host, 'Content-Type': 'application/x-www-form-urlencoded'})
            response = c.getresponse()
            code, data = response.status, response.read()
            c.close()
            return code, data

        def usage():
            send('usage status')
            time.sleep(.06)
            return json.loads((directory / 'usage_status.json').read_text())

        try:
            until(lambda: frame()[3] == 0)
            until(lambda: (frame()[5] >> 7) & 7 in (1, 2))
            time.sleep(.2)
            code, data = http('/scan')
            assert code == 200
            token = json.loads(data)['token']
            values = {'action': 'set', 'plan': 'opencode_go', 'key': 'test-key', 'token': token}
            assert http('/plan/key', values, host='invalid.example')[0] == 403
            assert http('/plan/key', dict(values, token='0' * 32))[0] == 403
            assert http('/plan/key', raw='')[0] == 400
            assert http('/plan/key', raw='x' * 1025)[0] == 413
            assert http('/plan/key', dict(values, key='short'))[0] == 400
            assert http('/plan/key', dict(values, key='test-key\r\n'))[0] == 400
            check('portal rejects bad Host/session/body/key')

            start = time.monotonic()
            assert http('/plan/key', values)[0] == 200
            assert time.monotonic() - start < .5
            until(lambda: usage()['has_key'] and not usage()['busy'])
            assert not usage()['has_snapshot']  # not connected yet
            check('key command accepted without blocking; offline snapshot stays empty')

            assert http('/connect', {'ssid': 'Guest-Open', 'pass': '', 'token': token})[0] == 202
            until(lambda: (frame()[5] >> 2) & 7 == 4)
            click(208, 195)
            until(lambda: frame()[3] == 7)
            start = time.monotonic()
            click(150, 82)
            until(lambda: frame()[3] == 8)
            time.sleep(.25)  # back chip has a 220 ms entrance animation
            click(24, 24)
            until(lambda: frame()[3] == 7)
            assert time.monotonic() - start < 1.0
            check('Usage can open and return while fetch is delayed')
            until(lambda: not usage()['busy'] and usage()['has_snapshot'])
            info = usage()
            assert info['result'] == 0 and info['rolling'] == 42 and info['weekly'] == 58
            check('worker publishes actual parsed fixture')

            click(150, 82)
            until(lambda: frame()[3] == 8)
            until(lambda: not usage()['busy'])
            click(271, 197)
            until(lambda: not usage()['busy'] and not usage()['has_key'])
            assert not usage()['has_snapshot']
            check('Clear removes key and cached snapshot')

            click(160, 197)
            until(lambda: frame()[3] == 6)
            until(lambda: (frame()[5] >> 7) & 7 in (1, 2))
            new = json.loads(http('/scan')[1])['token']
            assert new != token
            assert http('/plan/key', dict(values, token=token))[0] == 403
            values['token'] = new
            check('Set key opens Wi-Fi page; old AP token is rejected')
            long_key = 'K' * 256
            assert http('/plan/key', dict(values, key=long_key))[0] == 200
            until(lambda: usage()['busy'])
            assert http('/plan/key', dict(values, action='clear', key=''))[0] == 200
            until(lambda: not usage()['busy'] and not usage()['has_key'])
            time.sleep(.85)
            assert not usage()['has_snapshot']
            assert http('/plan/key', dict(values, key='K' * 257))[0] == 400
            check('maximum key works; Clear invalidates an in-flight fetch')

            assert http('/plan/key', dict(values, key='test-key-auth'))[0] == 200
            until(lambda: not usage()['busy'] and usage()['result'] == 2)
            check('auth failure is published asynchronously')
            text = log.read_text()
            assert long_key not in text and 'test-key-auth' not in text
            check('worker and portal logs omit key material')
            print(f'SUMMARY: {passed} PASS / 0 FAIL', flush=True)
        finally:
            send('quit')
            try: proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.terminate(); proc.wait(timeout=3)

if __name__ == '__main__': run()
