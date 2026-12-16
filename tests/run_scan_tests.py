"""Exercise the production Wi-Fi scan unit and its allocation failure paths."""
from pathlib import Path
import tempfile
from host_build import ROOT, run


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="s3media-scan-tests-") as directory:
        run(Path(directory), "wifi-scan", [ROOT / "tests/test_wifi_scan.c"], [
            "tests/host_stubs", "components/wifi/include",
        ])
