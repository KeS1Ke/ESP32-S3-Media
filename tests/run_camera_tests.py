"""Build the production DVP backend with deterministic host camera/RTOS stubs."""
from pathlib import Path
import tempfile
from host_build import ROOT, run

if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="s3media-camera-") as directory:
        component = ROOT / "components/camera"
        run(Path(directory), "camera", [
            ROOT / "tests/test_camera_dvp.cpp",
            component / "src/camera_dvp.cpp",
        ], ["tests/host_stubs", component / "include"])
