"""Host-only tests of production Wi-Fi queue and deferred persistence helpers."""
from pathlib import Path
import tempfile
from host_build import ROOT, run

def main():
    with tempfile.TemporaryDirectory(prefix='s3media-wifi-tests-') as directory:
        work=Path(directory)
        include = ('tests/host_stubs', 'components/wifi/include', 'components/wifi/src')
        run(work, 'wifi-control', [
            ROOT / 'tests/test_wifi_control.c',
            ROOT / 'components/wifi/src/wifi_control.c',
        ], include)
        run(work, 'wifi-station', [
            ROOT / 'tests/test_wifi_station.c',
        ], include)
        run(work, 'wifi-store', [
            ROOT / 'tests/test_credential_store.cpp',
            ROOT / 'components/wifi/src/wifi_store.cpp',
        ], include)

if __name__=='__main__':main()
