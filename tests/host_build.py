"""Build and run standalone firmware unit tests on the host."""
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def run(work, name, sources, includes=(), *, cxx=False):
    cc = os.environ.get("CC", "cc")
    cxx_compiler = os.environ.get("CXX", "c++")
    include_flags = ["-I" + str(ROOT / path) for path in includes]
    objects = []
    for index, source in enumerate(sources):
        source = Path(source)
        is_cxx = source.suffix in (".cc", ".cpp", ".cxx")
        cxx = cxx or is_cxx
        compiler = cxx_compiler if is_cxx else cc
        flags = ["-std=c++23", "-fno-exceptions", "-fno-rtti"] if is_cxx else ["-std=c17"]
        obj = work / f"{name}-{index}.o"
        subprocess.run(
            [compiler, *flags, "-Wall", "-Wextra", "-Werror", *include_flags,
             "-c", str(source), "-o", str(obj)],
            check=True,
        )
        objects.append(str(obj))

    binary = work / (name + (".exe" if os.name == "nt" else ""))
    subprocess.run(
        [cxx_compiler if cxx else cc, *objects, "-lm", "-o", str(binary)],
        check=True,
    )
    subprocess.run([str(binary)], check=True)
