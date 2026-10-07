# -*- coding: utf-8 -*-
"""Locate the firmware tree from inside the simulator directory.

The simulator can sit in two places, and both are supported on purpose:

  1. **Inside the firmware repository** — `<repo>/simulator/`, which is how it is
     committed to git and how a fresh clone looks. The firmware tree is then the
     simulator's parent directory.
  2. **Beside the build tree** — `<workspace>/simulator/` next to
     `<workspace>/00-build/box3_template/`, which is how this machine has been
     laid out. The firmware tree is then `../00-build/box3_template`.

Nothing else differs between the two, so the lookup is a two-candidate probe
rather than a configured path. If neither candidate exists the caller gets a
clear error instead of a confusing failure later on.
"""

from pathlib import Path

HERE = Path(__file__).resolve().parent

# A file that only exists in the firmware tree; used to recognise it.
_MARKER = Path("components") / "ui" / "src" / "ui_state.c"


def candidates() -> list[Path]:
    """Every directory the firmware tree could be, nearest first."""
    return [HERE.parent, HERE.parent / "00-build" / "box3_template"]


def firmware_root() -> Path:
    """Absolute path of the firmware tree, or raise with a readable message."""
    for path in candidates():
        if (path / _MARKER).is_file():
            return path
    tried = "\n".join(f"  - {p}" for p in candidates())
    raise SystemExit(
        "Cannot find the firmware tree. Looked for "
        f"{_MARKER.as_posix()} under:\n{tried}\n"
        "Put the simulator inside the firmware repository (<repo>/simulator), or "
        "beside the build tree (<workspace>/simulator next to "
        "<workspace>/00-build/box3_template)."
    )


if __name__ == "__main__":
    root = firmware_root()
    print(f"simulator : {HERE}")
    print(f"firmware  : {root}")
