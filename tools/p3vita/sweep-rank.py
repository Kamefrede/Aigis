#!/usr/bin/env python3
"""Ranks the picture pairs of sweep-fights.py and sweep-skills.py by how much they differ, so that a person looks only at the first ones.

    sweep-rank.py OUT [--sheets N] [--jobs N]

Writes OUT/rank.tsv (each stage of each fight, the most suspicious first), OUT/incomplete.tsv (fights without all pictures, with the reason) and
OUT/sheets/NN-UNIT-STAGE.jpg for the first N: the original above the port's best match, the worst tile framed.

A stage is a series of neighbouring pictures of one moment (open, wheel, hit, foe, fall, or the whole cast of a skill). How a stage is judged:
- The overall brightness is made equal first, up to 8 levels: the port is a few levels brighter.
- A picture is compared with every picture of the other side's series, and the nearest counts: the sides may be some frames apart.
- A cell of 4x4 pixels differs by its distance to the range of colours that the other picture has within one cell around it: a small shift, or text
  of another width, costs nothing. The mean over a tile of 32x32 pixels is the tile's difference, and the worst tile counts, both ways.
- steady: the median of the worst tiles over the series. A wrong texture or a lost model is in every picture. A random particle is not.
- peak: the largest worst tile of the series. palette: the share of colours that only one side's series has, which does not depend on poses.
- score = steady + peak / 4 + 40 * palette. Colours are 0 to 255.
"""
import argparse, concurrent.futures, json, os, re, shutil, statistics, subprocess, sys

from sweep_pictures import TILE, coarse, level, load, palette, palette_difference, ranges, shift, tiles

NEAREST = 3                  # pictures that the coarse comparison passes on
BRIGHTER = 8
STAGES = ("open", "wheel", "hit", "foe", "fall", "cast")
SIDES = ("original", "port")
WHOLE = (0, 15, 16)          # exit codes of sweep-fight.route: all pictures, or the game ended the fight: the enemy fled, or beat the party


def judge(job):
    """The row of one stage of one fight."""
    unit, stage, original, port = job
    sides = [load(original), load(port)]
    gap = round(statistics.median(level(p) for p in sides[1]) - statistics.median(level(p) for p in sides[0]))
    gap = max(-BRIGHTER, min(BRIGHTER, gap))
    sides[1] = [shift(p, -gap) for p in sides[1]]
    small = [[coarse(p) for p in side] for side in sides]
    wide = [[ranges(p) for p in side] for side in sides]
    found = []      # (worst tile's difference, tile, original index, port index)
    for me in (0, 1):
        for i, planes in enumerate(sides[me]):
            order = sorted(range(len(sides[1 - me])), key=lambda j: sum(abs(x - y) for x, y in zip(small[me][i], small[1 - me][j])))
            best = None
            for j in order[:NEAREST]:
                here, there = tiles(planes, wide[1 - me][j]), tiles(sides[1 - me][j], wide[me][i])
                tile = max(here, key=lambda t: max(here[t], there[t]))
                worst = max(here[tile], there[tile])
                if best is None or worst < best[0]:
                    best = (worst, tile, *((i, j) if me == 0 else (j, i)))
            found.append(best)
    steady, peak = statistics.median(f[0] for f in found), max(found)
    typical = min(found, key=lambda f: abs(f[0] - steady))
    colours = palette_difference(palette(sides[0]), palette(sides[1]))
    return {"unit": unit, "stage": stage, "score": round(steady + peak[0] / 4 + 40 * colours, 1), "steady": round(steady, 1), "peak": round(peak[0], 1),
            "palette": round(colours, 3), "brighter": gap, "typical": typical, "worst": peak, "files": (original, port)}


def pictures(folder, stage):
    found = [f for f in os.listdir(folder) if re.fullmatch(rf"shot_{stage}-\d+\.jpg", f)] if os.path.isdir(folder) else []
    return [os.path.join(folder, f) for f in sorted(found)]


def sheet(row, path):
    """The typical pair and the worst pair side by side, each with the original above, then both whole series, small."""
    original, port = row["files"]
    parts = []
    for _, (tx, ty), i, j in (row["typical"], row["worst"]):
        size = 4 * TILE
        frame = f"rectangle {tx * size},{ty * size} {(tx + 1) * size - 1},{(ty + 1) * size - 1}"
        parts.append(["(", *(x for f in (original[i], port[j]) for x in ("(", f, "-fill", "none", "-stroke", "red", "-draw", frame, ")")), "-append", ")"])
    series = [["(", *files, "-resize", "96x", "+append", ")"] for files in (original, port)]
    subprocess.run(["magick", "(", *parts[0], *parts[1], "+append", ")", *series[0], *series[1], "-append", "-quality", "85", path], check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out")
    p.add_argument("--sheets", type=int, default=30)
    p.add_argument("--jobs", type=int, default=4)
    a = p.parse_args()
    jobs, incomplete = [], []
    for unit in sorted(os.listdir(os.path.join(a.out, "units")), key=lambda u: (u[0] != "j", u[0], int(u[1:], 16))):
        folder = os.path.join(a.out, "units", unit)
        results = {}
        for side in SIDES:
            try:
                results[side] = json.load(open(os.path.join(folder, side + ".json")))
            except OSError:
                results[side] = {"code": None, "reason": "not played", "arena": None, "pictures": 0}
        if results["original"]["code"] not in WHOLE or any(results["original"][k] != results["port"][k] for k in ("code", "arena")):
            incomplete.append([unit] + [str(results[s][k]) for s in SIDES for k in ("reason", "pictures", "arena")])
        for stage in STAGES:
            files = [pictures(os.path.join(folder, side), stage) for side in SIDES]
            if all(files):
                jobs.append((unit, stage, *files))
    with concurrent.futures.ProcessPoolExecutor(a.jobs) as pool:
        table = sorted(pool.map(judge, jobs), key=lambda r: -r["score"])
    columns = ("unit", "stage", "score", "steady", "peak", "palette", "brighter")
    with open(os.path.join(a.out, "rank.tsv"), "w") as f:
        f.write("\t".join(("rank",) + columns) + "\n")
        f.writelines("\t".join([str(n)] + [str(r[c]) for c in columns]) + "\n" for n, r in enumerate(table, 1))
    with open(os.path.join(a.out, "incomplete.tsv"), "w") as f:
        f.write("unit\toriginal\tpictures\tarena\tport\tpictures\tarena\n")
        f.writelines("\t".join(row) + "\n" for row in incomplete)
    sheets = os.path.join(a.out, "sheets")
    shutil.rmtree(sheets, ignore_errors=True)
    os.makedirs(sheets)
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        list(pool.map(lambda nr: sheet(nr[1], os.path.join(sheets, f"{nr[0]:02d}-{nr[1]['unit']}-{nr[1]['stage']}.jpg")), enumerate(table[:a.sheets], 1)))
    print(f"{len(table)} stages ranked: {a.out}/rank.tsv, {min(a.sheets, len(table))} sheets, {len(incomplete)} fights not complete: {a.out}/incomplete.tsv")


if __name__ == "__main__":
    sys.exit(main())
