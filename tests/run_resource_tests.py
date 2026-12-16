"""Build the production resource guard against host runtime stubs."""
from pathlib import Path
import tempfile
from host_build import ROOT, run

if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="s3media-resource-") as directory:
        component = ROOT / "components/resource_guard"
        run(Path(directory), "resources", [
            ROOT / "tests/test_resource_guard.c",
            component / "src/resource_guard.c",
        ], ["tests/host_stubs", component / "include", component / "src"])
