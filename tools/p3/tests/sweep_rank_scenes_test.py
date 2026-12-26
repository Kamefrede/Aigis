#!/usr/bin/env python3
"""Host test for tools/p3vita/sweep-rank-scenes.py on made-up pictures: a fault stands above what the port is known to do otherwise, one-sided failures
come first, and a unit that is not played yet is left out.

Run: python3 tools/p3/tests/sweep_rank_scenes_test.py     (needs ImageMagick)
"""
import concurrent.futures
import random
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
WIDTH, HEIGHT = 640, 360
SIDES = ("original", "port")
random.seed(3)
NOISE = bytes(v for _ in range(HEIGHT // 8 * WIDTH // 8) for v in (random.randrange(60, 120), random.randrange(60, 120), random.randrange(60, 120)))
drawn = []


def box(colour, left, top, right, bottom):
    return ["-fill", colour, "-draw", f"rectangle {left},{top} {right},{bottom}"]


def letters(width, colour="white"):
    return [part for n in range(10) for part in box(colour, 20 + n * 2 * width, 328, 20 + n * 2 * width + width - 4, 342)]


def unit(out, name, port=(), brighter=3, name_colour="white", moments=("stand", "left"), results=("done", "done")):
    for side, result in zip(SIDES, results):
        if result is None:
            continue
        folder = out / name / side
        folder.mkdir(parents=True)
        (folder / "status").write_text(f"{result}\t1.0\t60\t4\t{'timed out' if result == 'failed' else ''}\n")
        late = side == "port"
        for moment in moments if result == "done" else ("failed",):
            for n in range(2):
                spark = box("white", *(lambda x, y: (x, y, x + 9, y + 9))(random.randrange(40, 380), random.randrange(100, 280)))
                changes = [*spark, *box("rgb(80,160,250)", 0, 322, 325, 350), *letters(12 if late else 16, name_colour if late else "white")]
                if late:
                    changes += [*(port if moment == "stand" else ()), "-evaluate", "add", f"{brighter / 2.55}%"]
                drawn.append((folder / f"{moment}-{n}.png", changes))


def draw(job):
    path, changes = job
    subprocess.run(["magick", "-size", f"{WIDTH // 8}x{HEIGHT // 8}", "-depth", "8", "rgb:-", "-filter", "Point", "-resize", f"{WIDTH}x{HEIGHT}!", *changes,
                    f"PNG8:{path}"], input=NOISE, check=True)


def main():
    with tempfile.TemporaryDirectory() as d:
        out = Path(d)
        unit(out, "F001_001_001")
        unit(out, "F001_001_002", port=box("rgb(20,230,20)", 200, 150, 263, 213))
        unit(out, "F001_001_003", port=["-region", "170x120+100+120", "-channel", "R", "-evaluate", "add", "8%", "+channel", "+region"])
        unit(out, "F001_001_004", brighter=25)
        unit(out, "F001_001_005", port=box("rgb(200,40,40)", 0, 322, 325, 350))
        unit(out, "E001_001", port=box("rgb(230,200,180)", 440, 120, 600, 359))
        unit(out, "E001_002", results=("done", "failed"))
        unit(out, "E001_003", results=("done", None))
        unit(out, "E001_004", results=("failed", "failed"))
        unit(out, "F001_001_006")
        for n in range(2):
            (out / "F001_001_006/port" / f"left-{n}.png").unlink(missing_ok=True)
        with concurrent.futures.ThreadPoolExecutor(4) as pool:
            list(pool.map(draw, [job for job in drawn if job[0].parts[-3:-1] != ("F001_001_006", "port") or job[0].name.startswith("stand")]))
        said = subprocess.run([sys.executable, str(ROOT / "tools/p3vita/sweep-rank-scenes.py"), d], check=True, capture_output=True, text=True).stdout
        head, *rows = [line.split("\t") for line in (out / "rank/rank.tsv").read_text().splitlines()]
        rows = [dict(zip(head, row)) for row in rows]
        score = {(r["unit"], r["moment"]): float(r["score"]) for r in rows if r["score"]}
        reason = {(r["unit"], r["moment"]): r["reason"] for r in rows}
        clean = max(score["F001_001_001", "stand"], score["F001_001_001", "left"])
        checks = {
            "a one-sided failure first": rows[0]["unit"] == "E001_002" and rows[0]["reason"] == "failed on port: timed out",
            "then the missing picture": (rows[1]["unit"], rows[1]["moment"], rows[1]["reason"]) == ("F001_001_006", "left", "missing picture"),
            "wrong texture": reason["F001_001_002", "stand"] == "tile" and score["F001_001_002", "stand"] > 5 * clean,
            "wrong texture leads": rows[3]["unit"] == "F001_001_002",
            "tint": reason["F001_001_003", "stand"] == "colour" and score["F001_001_003", "stand"] > 2 * clean,
            "brightness": reason["F001_001_004", "left"] == "brightness" and score["F001_001_004", "left"] > 2 * clean,
            "damaged name": reason["F001_001_005", "stand"] == "text" and score["F001_001_005", "stand"] > 2 * clean,
            "portrait on one side": reason["E001_001", "stand"] == "page" and clean < score["E001_001", "stand"] < score["F001_001_002", "stand"] / 2,
            "then a failure on both sides": (rows[2]["unit"], rows[2]["moment"]) == ("E001_004", "-") and ("E001_004", "failed") not in score,
            "units not played yet": "E001_003" not in {r["unit"] for r in rows} and "1 not played on both sides yet" in said,
            "sheets": sorted(p.name for p in (out / "rank").iterdir()) == ["clean.jpg", "rank.tsv", "worst-01.jpg", "worst-02.jpg"],
        }
        wrong = [name for name, good in checks.items() if not good]
        if wrong:
            print("FAIL:", ", ".join(wrong), said, *map(str, rows), sep="\n")
            return 1
    print("sweep_rank_scenes_test: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
