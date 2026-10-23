#!/usr/bin/env python3
"""Convert local media for BOX3 phone uploads using a locally installed FFmpeg."""
import argparse
import math
from pathlib import Path
import shutil
import subprocess
import tempfile

UPLOAD_LIMIT = 128 * 1024 * 1024


def convert(source, destination, *, ffmpeg="ffmpeg", seconds=None):
    source, destination = Path(source).resolve(), Path(destination).resolve()
    if not source.is_file():
        raise ValueError("Input must be an existing local file")
    if destination.exists():
        raise ValueError("Output already exists; choose another name")
    if destination.suffix.lower() not in (".avi", ".wav"):
        raise ValueError("Output must end in .avi (video) or .wav (audio)")
    if len(destination.name.encode("utf-8")) > 96 or any(
        c in destination.name for c in '/\\:*?"<>|'
    ) or any(ord(c) < 32 for c in destination.name) or destination.name.startswith('.'):
        raise ValueError("Choose an upload-compatible output name (at most 96 UTF-8 bytes)")
    if seconds is not None and (not math.isfinite(seconds) or seconds <= 0):
        raise ValueError("Duration must be a positive finite number")
    # Temporary output is removed on failure; existing files are never replaced.
    with tempfile.TemporaryDirectory(prefix="box3-media-", dir=destination.parent) as work:
        temporary = Path(work) / ("converted" + destination.suffix.lower())
        command = [ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin", "-n",
                   "-i", str(source)]
        if seconds is not None:
            command += ["-t", str(seconds)]
        if destination.suffix.lower() == ".avi":
            command += ["-map", "0:v:0", "-map", "0:a:0?",
                        "-vf", "scale=320:240:force_original_aspect_ratio=decrease:force_divisible_by=2,"
                        "pad=320:240:(ow-iw)/2:(oh-ih)/2,fps=15",
                        "-c:v", "mjpeg", "-pix_fmt", "yuvj420p", "-q:v", "5",
                        "-threads", "1"]
        else:
            command += ["-map", "0:a:0", "-vn"]
        command += ["-c:a", "pcm_s16le", "-ar", "22050", "-ac", "1",
                    "-map_metadata", "-1", str(temporary)]
        subprocess.run(command, check=True)
        if not 0 < temporary.stat().st_size <= UPLOAD_LIMIT:
            raise ValueError("Converted file exceeds 128 MiB; use --seconds to shorten it")
        # Exclusive creation also protects against a destination created during conversion.
        with destination.open("xb") as output:
            try:
                with temporary.open("rb") as data:
                    shutil.copyfileobj(data, output)
            except BaseException:
                output.close()
                destination.unlink()
                raise
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path, help="New .avi or .wav file")
    parser.add_argument("--seconds", type=float, help="Convert only the first N seconds")
    parser.add_argument("--ffmpeg", default="ffmpeg", help="Path to the FFmpeg executable")
    args = parser.parse_args()
    try:
        output = convert(args.source, args.destination, ffmpeg=args.ffmpeg, seconds=args.seconds)
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Conversion failed: {error}\n")
    print(f"Ready: {output}\nTransfer this file to your phone, then upload in the paired BOX3 page.")


if __name__ == "__main__":
    main()
