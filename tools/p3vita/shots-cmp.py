#!/usr/bin/env python3
"""Compares the checkpoint captures of a run against a reference set, pixel by pixel.

    shots-cmp.py REFERENCE_DIR RUN_DIR

Pairs REFERENCE_DIR/shot_<name>.png with RUN_DIR/shot_<name>.png and prints one row per name: the differing pixels, their share of the frame and the largest difference of one channel (0-255). When both directories hold an
audio.txt (P4PC_AUDIO_HASH), its last line is compared too. Exit 0 when every capture is identical, both have the same flips and the
audio matches. Needs ImageMagick's `magick`. With P4PC_CAPTURE_PNG=.../shot_%d.png a name is a flip of P4PC_CAPTURE_FRAMES or a
route's `shot` tag.
"""
import subprocess
import sys
from pathlib import Path


def shots(directory):
    return {path.name[len("shot_"):-len(".png")]: path for path in Path(directory).glob("shot_*.png")}


def flips_first(name):
    return (0, int(name), "") if name.isdigit() else (1, 0, name)


# `magick compare` prints its metric on stderr.
def magick(*args):
    done = subprocess.run(["magick", *args], capture_output=True, text=True)
    return (done.stdout or done.stderr).strip()


# Returns the two sizes, the differing pixels and the largest channel difference of two captures.
def compare(a, b):
    size_a, size_b = magick("identify", "-format", "%wx%h", a), magick("identify", "-format", "%wx%h", b)
    if size_a != size_b:
        return size_a, size_b, None, None
    pixels = int(magick("compare", "-alpha", "off", "-metric", "AE", a, b, "null:").split()[0])
    largest = int(magick(a, b, "-alpha", "off", "-compose", "difference", "-composite", "-separate", "-evaluate-sequence", "max",
                         "-format", "%[fx:int(255*maxima+0.5)]", "info:"))
    return size_a, size_b, pixels, largest


def last_line(path):
    lines = path.read_text(errors="replace").strip().splitlines()
    return lines[-1] if lines else ""


def main():
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    reference_dir, run_dir = Path(sys.argv[1]), Path(sys.argv[2])
    reference, run = shots(reference_dir), shots(run_dir)
    if not reference:
        print(f"no shot_<name>.png in {reference_dir}", file=sys.stderr)
        return 2
    differing = 0
    print(f"{'capture':>20} {'pixels':>8} {'share':>7} {'max':>4}")
    for name in sorted(set(reference) | set(run), key=flips_first):
        if name not in run or name not in reference:
            print(f"{name:>20} only in {reference_dir if name in reference else run_dir}")
            differing += 1
            continue
        size_a, size_b, pixels, largest = compare(reference[name], run[name])
        if pixels is None:
            print(f"{name:>20} size {size_a} against {size_b}")
            differing += 1
            continue
        width, height = map(int, size_a.split("x"))
        share = 100 * pixels / (width * height)
        print(f"{name:>20} {pixels:>8} {share:>6.2f}% {largest:>4}")
        differing += pixels > 0
    audio_a, audio_b = reference_dir / "audio.txt", run_dir / "audio.txt"
    audio_same = True
    if audio_a.is_file() and audio_b.is_file():
        audio_same = last_line(audio_a) == last_line(audio_b)
        print(f"audio: {'same' if audio_same else 'differs'} ({last_line(audio_a)} / {last_line(audio_b)})")
    print(f"{differing} of {len(set(reference) | set(run))} captures differ")
    return 0 if differing == 0 and audio_same else 1


if __name__ == "__main__":
    sys.exit(main())
