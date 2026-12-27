#!/usr/bin/env python3
"""Finds small faults in the picture pairs of the sweeps that sweep-rank.py and sweep-rank-scenes.py cannot see, and shows them as close-ups.

    closeups.py scan OUT PAIRS... [--jobs N]          PAIRS: folders of sweep-scenes.py, sweep-fights.py or sweep-skills.py, or of menu pictures
    closeups.py show OUT [--rank TSV...] [--limit N] [--least N] [--sheets N]
                      [--reason edge ...] [--zone scene]
    closeups.py prove OUT PAIRS... [--moments N] [--least N]

scan writes OUT/tiles.tsv, up to eight places in the scene and eight in the text for each moment. A run that stopped goes on where it was. show writes OUT/close.tsv and OUT/close-NN.jpg, with the reason and zone in the name if given:
one close-up for each group, those first that stand out most from the other places of their moment (a moving camera makes all of them high), four times enlarged, the original above the port. With --rank it leaves out the moments that scored --limit or more in the
first comparison. prove puts mild faults of several sizes into copies of pictures and tells how many are found.

A picture is compared at full resolution in tiles of 12x12 pixels, 6 apart. Each region of the port's picture is first moved to where it fits best, by
parts of a pixel. The measures of a tile, each in units of its scale:
- edge: how far the gradients differ in direction and strength. A mirrored or shifted pattern has the same colours but other gradients.
- colour: how far its mean colour moves away from grey. light: how far its brightness moves against the whole picture.
- lost, extra: thin lines and spots of the original, or of the port, without a like one within 2 pixels on the other side.
The largest counts, in the pair of neighbouring pictures where it is least, minus half of what the most
alike neighbours of one side differ.

Places on the calendar, the text box and the like are of the zone `text`. They come after the others.
"""
import argparse, collections, concurrent.futures, csv, ctypes, itertools, os, random, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SIDES = ("original", "port")
CELL = 6
MEASURES = ("edge", "colour", "lost", "extra", "light")
SCALE = (2.5, 2.5, .5, .5, 12.0)     # about what one tile in a hundred of a sound pair has
KEPT, APART = 8, 4               # places of a moment in each zone, and cells between them
LOOK, AROUND = 6, 36             # a place's look is LOOK x LOOK points of the AROUND pixels about it
NEAR, ALIKE = 18, 12
A_SHEET, ACROSS, CROP = 24, 8, 56
COLUMNS = ("folder", "unit", "moment", "score", *MEASURES, "x", "y", "width", "height", "zone", "original", "port", "look")
TEXT = ((.34, 0, 1, .19), (.70, 0, 1, .26), (0, .86, .52, 1))
TALK = ((.02, .68, .98, 1), (.63, .23, 1, 1))     # the box and the portrait


def library(out):
    path, source = os.path.join(out, "closeups.so"), os.path.join(HERE, "closeups.c")
    if not os.path.exists(path) or os.path.getmtime(path) < os.path.getmtime(source):
        subprocess.run(["cc", "-O3", "-march=native", "-ffast-math", "-shared", "-fPIC", "-o", path, source, "-lm"], check=True)
    return ctypes.CDLL(path)


def moments(folder):
    """(unit, moment, the original's pictures, the port's, size)"""
    top = os.path.join(folder, "units") if os.path.isdir(os.path.join(folder, "units")) else folder
    for unit in sorted(os.listdir(top)):
        sides = []
        for side in SIDES:
            found = collections.defaultdict(dict)
            place = os.path.join(top, unit, side)
            for name in os.listdir(place) if os.path.isdir(place) else ():
                if match := re.fullmatch(r"(?:shot_)?(.+?)(?:-(\d+))?\.(?:png|jpg)", name):
                    found[match[1]][int(match[2] or 0)] = os.path.join(place, name)
            sides.append(found)
        fight, menu = top != folder, unit.startswith("pictures")
        for moment in sorted(set(sides[0]) & set(sides[1]) - {"failed"}):
            a, b = (side[moment] for side in sides)
            if menu:
                for n in sorted(set(a) & set(b)):
                    yield unit, f"{moment}-{n}", [a[n]], [b[k] for k in (n - 1, n, n + 1) if k in b], (800, 448)
            elif moment == "cast":      # its pictures differ, and some are all dark: each third is a moment of its own
                for n in sorted(set(a) & set(b))[1::3]:
                    yield unit, f"cast-{n}", [a[n]], [b[k] for k in range(n - 2, n + 3) if k in b], (480, 272)
            else:
                yield unit, moment, [a[k] for k in sorted(a)], [b[k] for k in sorted(b)], (480, 272) if fight else (640, 360)


def load(files, size):
    return subprocess.run(["magick", *files, "-resize", "%dx%d!" % size, "-depth", "8", "rgb:-"], capture_output=True, check=True).stdout


def judge(lib, pixels, size, counts):
    """The scores of all tiles, their measures and pairs"""
    w, h = size
    cells = (w // CELL) * (h // CELL)
    best, measures, pair = (ctypes.c_float * cells)(), (ctypes.c_float * (cells * len(MEASURES)))(), (ctypes.c_int * cells)()
    lib.judge(bytes(pixels), w, h, *counts, (ctypes.c_float * len(SCALE))(*SCALE), best, measures, pair)
    return best, measures, pair


def places(best, size, least, where):
    """The cells of the highest tiles of one zone, some way apart. where: (unit, moment, zone)

    Not the lowest: the last line of the original's pictures is always dark."""
    across, down = size[0] // CELL, size[1] // CELL
    chosen = []
    order = sorted((k for k in range(across * (down - 2)) if least <= best[k] < 1e8), key=lambda k: -best[k])
    for k in order:
        x, y = k % across, k // across
        if all(max(abs(x - a), abs(y - b)) > APART for a, b in chosen) and zone(*where[:2], size, x * CELL, y * CELL) == where[2]:
            chosen.append((x, y))
            if len(chosen) == KEPT:
                break
    return chosen


def look(pixels, picture, size, x, y):
    w, h = size
    out = bytearray()
    for j in range(LOOK):
        for i in range(LOOK):
            px = min(w - 2, max(0, x + CELL + int((i + .5) * AROUND / LOOK) - AROUND // 2))
            py = min(h - 2, max(0, y + CELL + int((j + .5) * AROUND / LOOK) - AROUND // 2))
            at = [((picture * h + py + b) * w + px + a) * 3 for a in (0, 1) for b in (0, 1)]
            out += bytes(sum(pixels[k + c] for k in at) // 4 for c in range(3))
    return out.hex()


def zone(unit, moment, size, x, y):
    boxes = TEXT + (TALK if unit.startswith("E") or moment == "busy" else ())
    x, y = (x + CELL) / size[0], (y + CELL) / size[1]
    return "text" if any(l <= x < r and t <= y < b for l, t, r, b in boxes) else "scene"


def scan(job):
    out, folder, (unit, moment, a, b, size) = job
    try:
        pixels = load(a + b, size)
    except subprocess.CalledProcessError:
        return [[folder, unit, moment, "unreadable"] + [""] * (len(COLUMNS) - 4)]
    best, measures, pair = judge(library(out), pixels, size, (len(a), len(b)))
    rows = []
    for cx, cy in (place for name in ("scene", "text") for place in places(best, size, .6, (unit, moment, name))):
        k = cy * (size[0] // CELL) + cx
        i, j = divmod(pair[k], len(b))
        x, y = cx * CELL, cy * CELL
        parts = measures[k * len(MEASURES):(k + 1) * len(MEASURES)]
        rows.append([folder, unit, moment, f"{best[k]:.2f}", *(f"{m:.2f}" for m in parts), x, y, *size, zone(unit, moment, size, x, y), a[i], b[j],
                     look(pixels, i, size, x, y) + look(pixels, len(a) + j, size, x, y)])
    return rows or [[folder, unit, moment, 0] + [""] * (len(COLUMNS) - 4)]


def read(path):
    with open(path) as f:
        return [row for row in csv.DictReader(f, delimiter="\t") if row["look"] is not None]


def run_scan(a):
    table = os.path.join(a.out, "tiles.tsv")
    done = {(r["folder"], r["unit"], r["moment"]) for r in read(table)} if os.path.exists(table) else set()
    jobs = [(a.out, folder, m) for folder in map(os.path.abspath, a.pairs) for m in moments(folder) if (folder, m[0], m[1]) not in done]
    with open(table, "a") as f, concurrent.futures.ProcessPoolExecutor(a.jobs) as pool:
        if not done:
            f.write("\t".join(COLUMNS) + "\n")
        for rows in pool.map(scan, jobs, chunksize=2):
            f.write("".join("\t".join(map(str, row)) + "\n" for row in rows))
            f.flush()
    print(f"{len(jobs)} moments scanned, {len(done)} were done")


def scene_of(row):
    """What is likely to stay in one place: the room file, the event, the fight's stage"""
    unit = row["unit"]
    return unit[:8] if unit[0] == "F" else unit[:4] if unit[0] == "E" else unit, row["moment"].split("-")[0] if unit[0] == "F" else ""


def reason(row):
    return max(zip((float(row[m]) / s for m, s in zip(MEASURES, SCALE)), MEASURES))[1]


def card(name, row):
    w, h, x, y = (int(row[k]) for k in ("width", "height", "x", "y"))
    left, top = (min(most - CROP, max(0, v + CELL - CROP // 2)) for v, most in ((x, w), (y, h)))
    l, t = 4 * (x - left), 4 * (y - top)
    crops = [part for side in SIDES for part in ("(", row[side], "-resize", f"{w}x{h}!", "-crop", f"{CROP}x{CROP}+{left}+{top}", "+repage", "-filter", "point",
             "-resize", "400%", "-fill", "none", "-stroke", "red", "-draw", f"rectangle {l},{t} {l + 8 * CELL},{t + 8 * CELL}", ")")]
    label = f"{name}\\n{row['unit']} {row['moment']} {x},{y}"
    return ["(", *crops, "-append", "-background", "white", "-stroke", "none", "-fill", "black", "-pointsize", "14", "-gravity", "north", "-splice", "0x36",
            "-annotate", "+0+2", label, "+gravity", "-bordercolor", "white", "-border", "3", ")"]


def run_show(a):
    name = "-".join(["close", *(a.reason if a.reason != MEASURES else ()), *(a.zone if len(a.zone) == 1 else ())])
    old = {}
    for path in a.rank:
        with open(path) as f:
            for r in csv.DictReader(f, delimiter="\t"):
                if r["score"]:
                    old[r["unit"], r.get("moment") or r["stage"]] = float(r["score"])
    rows = [r for r in read(os.path.join(a.out, "tiles.tsv")) if r["look"]]
    whole = collections.defaultdict(list)
    for r in rows:
        r["zone"] = zone(r["unit"], r["moment"], (int(r["width"]), int(r["height"])), int(r["x"]), int(r["y"]))
        whole[r["folder"], r["unit"], r["moment"], r["zone"]].append(float(r["score"]))
    for r in rows:
        others = sorted(whole[r["folder"], r["unit"], r["moment"], r["zone"]], reverse=True)
        r["alone"] = float(r["score"]) / max(1, others[5] if len(others) > 5 else 0)
    rows = [r for r in rows if float(r["score"]) >= a.least and old.get((r["unit"], r["moment"].split("-")[0]), 0) < a.limit]
    rows = [r for r in rows if reason(r) in a.reason and r["zone"] in a.zone]
    rows.sort(key=lambda r: (r["zone"] == "text", -r["alone"]))
    n, size = len(rows), 2 * LOOK * LOOK * 3
    scenes = {s: k for k, s in enumerate(dict.fromkeys(map(scene_of, rows)))}
    ints = lambda values: (ctypes.c_int * n)(*values)
    label = (ctypes.c_int * n)()
    count = library(a.out).group(n, size, bytes.fromhex("".join(r["look"] for r in rows)), ints(scenes[scene_of(r)] for r in rows),
                                 ints(int(r["x"]) for r in rows), ints(int(r["y"]) for r in rows), NEAR, ctypes.c_float(ALIKE), label)
    groups = [[] for _ in range(count)]
    for r, g in zip(rows, label):
        groups[g].append(r)
    with open(os.path.join(a.out, name + ".tsv"), "w") as f:
        f.write("group\tsheet\tplaces\tunits\tscore\treason\tzone\tx\ty\tfirst\tall\n")
        for g, members in enumerate(groups):
            r, units = members[0], sorted({m["unit"] for m in members})
            f.write("\t".join(map(str, (g, g // A_SHEET + 1, len(members), len(units), r["score"], reason(r), r["zone"], r["x"], r["y"], f"{r['unit']} {r['moment']}", " ".join(units)))) + "\n")
    cards = [card(f"{g} n{len(m)} {m[0]['score']}", m[0]) for g, m in enumerate(groups[:a.sheets * A_SHEET])]

    def sheet(n):
        mine = cards[n:n + A_SHEET]
        lines = [part for k in range(0, len(mine), ACROSS) for part in ("(", *itertools.chain(*mine[k:k + ACROSS]), "+append", ")")]
        subprocess.run(["magick", *lines, "-append", "-quality", "88", os.path.join(a.out, f"{name}-{n // A_SHEET + 1:02d}.jpg")], check=True)
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        list(pool.map(sheet, range(0, len(cards), A_SHEET)))
    print(f"{n} places in {count} groups, {sum(g[0]['zone'] == 'text' for g in groups)} of them text; {len(cards)} on sheets")


def spoil(pixels, size, counts, fault, x, y, s):
    """Puts a fault of s x s pixels into every picture of the port. A lost spot or line is one that only the original has."""
    w, h = size
    at = lambda n, px, py: ((n * h + py) * w + px) * 3
    for n in range(sum(counts)):
        if fault in ("spot", "outline"):
            for j, i in itertools.product(range(s), range(s)) if n < counts[0] else ():
                if fault == "outline":
                    by = -60 if i == s // 2 else 0
                else:
                    by = round(60 * max(0, 1 - ((i - (s - 1) / 2) ** 2 + (j - (s - 1) / 2) ** 2) / (s / 2) ** 2))
                for k in range(at(n, x + i, y + j), at(n, x + i, y + j) + 3):
                    pixels[k] = min(255, max(0, pixels[k] + by))
        elif n >= counts[0]:
            rows = [bytes(pixels[at(n, x, y + j):at(n, x + s + 2, y + j)]) for j in range(s)]
            for j, i in itertools.product(range(s), range(s)):
                k, row = at(n, x + i, y + j), rows[j]
                if fault == "mirrored":
                    pixels[k:k + 3] = row[(s - 1 - i) * 3:(s - i) * 3]
                elif fault == "hue":
                    pixels[k] = min(255, pixels[k] + 6)
                else:
                    by = 2 * w / 960
                    f = int(by)
                    pixels[k:k + 3] = bytes(round((1 - by + f) * row[(i + f) * 3 + c] + (by - f) * row[min(i + f + 1, s + 1) * 3 + c]) for c in range(3))


FAULTS, SIZES = ("mirrored", "shifted", "spot", "outline", "hue"), (12, 18, 24, 36, 48, 72)     # sizes in pixels of the 960x544 picture


def prove(job):
    out, (unit, moment, a, b, size), seed, least = job
    lib, dice, counts = library(out), random.Random(seed), (len(a), len(b))
    pixels, w = load(a + b, size), size[0]
    before = judge(lib, pixels, size, counts)[0]
    found = []

    def pattern(x, y, s):
        rows = [pixels[((counts[0] * size[1] + y + j) * w + x) * 3 + 1:((counts[0] * size[1] + y + j) * w + x + s) * 3:3] for j in range(s)]
        return sum(abs(r[i] - r[i - 1]) for r in rows for i in range(1, s)) / (s * s)
    for fault in FAULTS:
        for wide in SIZES:
            s = max(2, round(wide * w / 960))
            spots = [(dice.randrange(6, w - s - 8), dice.randrange(size[1] // 6, size[1] * 2 // 3 - s)) for _ in range(12)]
            x, y = max(spots, key=lambda p: pattern(*p, s)) if fault in ("mirrored", "shifted") else spots[0]
            copy = bytearray(pixels)
            spoil(copy, size, counts, fault, x, y, s)
            after = judge(lib, copy, size, counts)[0]
            across = w // CELL
            here = {(cx, cy) for cx in range((x - CELL) // CELL, (x + s) // CELL + 1) for cy in range((y - CELL) // CELL, (y + s) // CELL + 1)}
            hit = any(after[cy * across + cx] >= least and after[cy * across + cx] > before[cy * across + cx] + .1 for cx, cy in here)
            found.append((fault, wide, hit and bool(here & set(places(after, size, least, (unit, moment, "scene"))))))
    return found


def run_prove(a):
    chosen = [m for folder in a.pairs for m in random.Random(1).sample(list(moments(os.path.abspath(folder))), a.moments)]
    total = collections.Counter()
    with concurrent.futures.ProcessPoolExecutor(a.jobs) as pool:
        for found in pool.map(prove, [(a.out, m, n, a.least) for n, m in enumerate(chosen)]):
            total.update((fault, wide) for fault, wide, hit in found if hit)
    print(f"found of {len(chosen)}, by size in pixels of 960x544\nfault\t" + "\t".join(map(str, SIZES)))
    for fault in FAULTS:
        print(fault + "\t" + "\t".join(str(total[fault, wide]) for wide in SIZES))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("what", choices=("scan", "show", "prove"))
    p.add_argument("out")
    p.add_argument("pairs", nargs="*")
    p.add_argument("--jobs", type=int, default=8)
    p.add_argument("--rank", nargs="*", default=[])
    p.add_argument("--limit", type=float, default=1e9)
    p.add_argument("--least", type=float, default=1)
    p.add_argument("--reason", nargs="*", choices=MEASURES, default=MEASURES)
    p.add_argument("--zone", nargs="*", choices=("scene", "text"), default=("scene", "text"))
    p.add_argument("--sheets", type=int, default=10)
    p.add_argument("--moments", type=int, default=100)
    a = p.parse_args()
    os.makedirs(a.out, exist_ok=True)
    library(a.out)
    {"scan": run_scan, "show": run_show, "prove": run_prove}[a.what](a)


if __name__ == "__main__":
    sys.exit(main())
