#!/usr/bin/env python3
"""Host test for tools/p3vita/sweep-rank.py on made-up pictures: what the port is known to do otherwise costs little, one wrong patch comes first.

Run: python3 tools/p3/tests/sweep_rank_test.py     (needs ImageMagick)
"""
import importlib.util
import json
import random
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools" / "p3vita"))
spec = importlib.util.spec_from_file_location("sweep_rank", ROOT / "tools" / "p3vita" / "sweep-rank.py")
sr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sr)
WIDTH, HEIGHT = 480, 272
random.seed(3)
NOISE = [[random.randrange(30, 140) for _ in range(WIDTH // 8 + 40)] for _ in range(HEIGHT // 8)]


def picture(path, move=0, brighter=0, patch=None, spark=None):
    """A floor of coarse noise that moves by `move` pixels a picture, a wrong green patch, and a white spark at a random place."""
    out = bytearray()
    for y in range(HEIGHT):
        row = NOISE[y // 8]
        for x in range(WIDTH):
            v = row[(x + move) // 8] + brighter
            pixel = (v, v // 2, 200 - v)
            if patch and patch[0] <= x < patch[0] + 40 and patch[1] <= y < patch[1] + 40:
                pixel = (20, 230, 20)
            if spark and abs(x - spark[0]) + abs(y - spark[1]) < 8:
                pixel = (255, 255, 255)
            out += bytes(pixel)
    subprocess.run(["magick", "-size", f"{WIDTH}x{HEIGHT}", "-depth", "8", "rgb:-", "-quality", "88", str(path)], input=out, check=True)


def fight(out, unit, codes=(0, 0), **port):
    for side, code in zip(sr.SIDES, codes):
        folder = out / "units" / unit / side
        folder.mkdir(parents=True)
        for n in range(4):
            late = side == "port"
            spark = (random.randrange(40, 440), random.randrange(40, 230)) if n == 2 else None
            picture(folder / f"shot_hit-{n}.jpg", move=6 * n + (3 if late else 0), brighter=4 if late else 0, spark=spark, **(port if late else {}))
        (out / "units" / unit / (side + ".json")).write_text(json.dumps({"code": code, "reason": "", "arena": "221_001", "pictures": 4}))


def main():
    with tempfile.TemporaryDirectory() as d:
        out = Path(d)
        fight(out, "j1")
        fight(out, "j2", patch=(200, 100))
        fight(out, "a3")
        fight(out, "a4", codes=(15, 15))
        fight(out, "a5", codes=(15, 0))
        fight(out, "a6", codes=(14, 14))
        subprocess.run([sys.executable, str(ROOT / "tools/p3vita/sweep-rank.py"), d, "--sheets", "1"], check=True)
        rows = [line.split("\t") for line in (out / "rank.tsv").read_text().splitlines()[1:]]
        incomplete = [line.split("\t")[0] for line in (out / "incomplete.tsv").read_text().splitlines()[1:]]
        good = [sorted(incomplete) == ["a5", "a6"], rows[0][1] == "j2", float(rows[0][4]) > 4 * float(rows[1][4]), len(list((out / "sheets").iterdir())) == 1]
        if not all(good):
            print("FAIL:", good, rows, incomplete)
            return 1
    print("sweep_rank_test: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
