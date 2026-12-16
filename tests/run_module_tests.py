"""Build the media command queue admission tests."""
from pathlib import Path
import tempfile
from host_build import ROOT, run

if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="s3media-modules-") as directory:
        media = ROOT / "components/media/src"
        run(Path(directory), "modules", [
            ROOT / "tests/test_module_actions.c",
            media / "media_command_queue.c",
        ], ["components/media/src"])
